use crunchyroll_bridge::protocol::*;
use serde_json::{Value, json};

fn parsed(line: &str) -> Value {
    assert!(!line.contains('\n'));
    serde_json::from_str(line).unwrap()
}

#[test]
fn requests_are_parsed_by_method() {
    assert_eq!(parse_request(r#"{"id":1,"method":"hello"}"#), Ok(Request { id: 1, call: Call::Hello }));
    assert_eq!(parse_request(r#"{"id":2,"method":"cancelLogin","params":{}}"#),
               Ok(Request { id: 2, call: Call::CancelLogin }));
    assert_eq!(
        parse_request(r#"{"id":3,"method":"resume","params":{"session":{"token":"T","deviceId":"D"}}}"#),
        Ok(Request { id: 3, call: Call::Resume { session: Session { token: "T".into(), device_id: "D".into() } } })
    );
}

#[test]
fn unusable_requests_report_the_id_when_readable() {
    assert_eq!(parse_request(r#"{"id":7,"method":"nope"}"#), Err(Some(7)));
    assert_eq!(parse_request(r#"{"id":8,"method":"resume"}"#), Err(Some(8)));
    assert_eq!(parse_request("not json"), Err(None));
}

#[test]
fn responses_carry_the_request_id() {
    assert_eq!(parsed(&result_line(2, json!({"a": "b\nc"}))), json!({"id": 2, "result": {"a": "b\nc"}}));
    assert_eq!(parsed(&error_line(3, ErrorCode::RateLimited)), json!({"id": 3, "error": {"code": "rate_limited"}}));
}

#[test]
fn failures_map_to_codes_without_their_text() {
    use ErrorCode::*;
    let auth = Some("invalid - auth.obtain_access_token.oauth2");
    assert_eq!(code_for(Failure::Http(400), auth), Unauthorized);
    assert_eq!(code_for(Failure::Http(401), None), Unauthorized);
    assert_eq!(code_for(Failure::Authentication, None), Unauthorized);
    assert_eq!(code_for(Failure::Blocked, None), Blocked);
    assert_eq!(code_for(Failure::Http(429), None), RateLimited);
    assert_eq!(code_for(Failure::Http(503), None), Network);
    assert_eq!(code_for(Failure::Network, None), Network);
    assert_eq!(code_for(Failure::Http(400), None), InvalidResponse);
    assert_eq!(code_for(Failure::Http(404), None), InvalidResponse);
    assert_eq!(code_for(Failure::Decode, None), InvalidResponse);
    assert_eq!(code_for(Failure::Other, None), Internal);
}

#[test]
fn debug_output_hides_the_session() {
    let session = Session { token: "SECRET".into(), device_id: "DEVICE".into() };
    let request = Request { id: 1, call: Call::Resume { session } };
    let text = format!("{request:?}");
    assert!(!text.contains("SECRET") && !text.contains("DEVICE"), "{text}");
}
