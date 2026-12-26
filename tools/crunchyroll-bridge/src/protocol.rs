//! One JSON message per line. Errors carry only a code: never free text, URLs or response bodies.

use crunchyroll_rs::error::{Error, ErrorKind};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::fmt;

pub const PROTOCOL_VERSION: u32 = 1;

#[derive(Debug, PartialEq)]
pub struct Request {
    pub id: u64,
    pub call: Call,
}

#[derive(Debug, PartialEq, Deserialize)]
#[serde(tag = "method", content = "params", rename_all = "camelCase")]
pub enum Call {
    Hello,
    Login,
    CancelLogin,
    Resume { session: Session },
    History,
    Shutdown,
}

/// What the application stores to restore a login.
#[derive(Clone, PartialEq, Serialize, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct Session {
    pub token: String,
    pub device_id: String,
}

impl fmt::Debug for Session {
    fn fmt(&self, formatter: &mut fmt::Formatter<'_>) -> fmt::Result {
        formatter.write_str("Session(***)")
    }
}

#[derive(Clone, PartialEq, Serialize)]
pub struct Profile {
    pub id: String,
    pub name: String,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize)]
#[serde(rename_all = "snake_case")]
pub enum ErrorCode {
    LoginCancelled,
    WebviewUnavailable,
    NotAuthenticated,
    Unauthorized,
    Network,
    RateLimited,
    Blocked,
    InvalidResponse,
    Internal,
}

/// Fails with the request id when it could be read, so the caller still gets an answer.
pub fn parse_request(line: &str) -> Result<Request, Option<u64>> {
    let mut message: Value = serde_json::from_str(line).map_err(|_| None)?;
    let id = message.get("id").and_then(Value::as_u64).ok_or(None)?;
    // Calls without parameters may still carry an empty "params".
    if message["params"].as_object().is_some_and(|params| params.is_empty())
        && let Some(fields) = message.as_object_mut()
    {
        fields.remove("params");
    }
    let call = Call::deserialize(message).map_err(|_| Some(id))?;
    Ok(Request { id, call })
}

pub fn result_line(id: u64, result: Value) -> String {
    json!({ "id": id, "result": result }).to_string()
}

pub fn error_line(id: u64, code: ErrorCode) -> String {
    json!({ "id": id, "error": { "code": code } }).to_string()
}

/// Library failure reduced to what decides the code.
#[derive(Clone, Copy, Debug)]
pub enum Failure {
    Http(u16),
    Network,
    Blocked,
    Decode,
    Authentication,
    Other,
}

pub fn code_for(failure: Failure, message: Option<&str>) -> ErrorCode {
    match failure {
        Failure::Blocked => ErrorCode::Blocked,
        Failure::Authentication | Failure::Http(401) => ErrorCode::Unauthorized,
        // The token endpoint answers 400 with an "auth.*" code when the login is no longer accepted.
        Failure::Http(400) if message.is_some_and(|text| text.contains("auth.")) => ErrorCode::Unauthorized,
        Failure::Http(429) => ErrorCode::RateLimited,
        Failure::Http(500..) | Failure::Network => ErrorCode::Network,
        Failure::Http(_) | Failure::Decode => ErrorCode::InvalidResponse,
        Failure::Other => ErrorCode::Internal,
    }
}

pub fn error_code(error: &Error) -> ErrorCode {
    let failure = match error.kind() {
        ErrorKind::Block { .. } => Failure::Blocked,
        ErrorKind::Authentication => Failure::Authentication,
        ErrorKind::Request { status: Some(status) } => Failure::Http(status.as_u16()),
        ErrorKind::Request { status: None } => Failure::Network,
        ErrorKind::Decode { .. } => Failure::Decode,
        ErrorKind::Input | ErrorKind::Internal => Failure::Other,
    };
    code_for(failure, error.message())
}
