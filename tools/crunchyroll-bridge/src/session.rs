//! Login, renewal and history through crunchyroll-rs.

use crate::history::{HistoryItem, convert};
use crate::protocol::{ErrorCode, Profile, Session, error_code};
use crunchyroll_rs::Crunchyroll;
use crunchyroll_rs::auth::{DeviceIdentifier, SessionToken};
use crunchyroll_rs::error::Error;
use futures_util::StreamExt;
use std::time::Duration;

/// Shorter than the application's own limit, so it receives the reason instead of giving up first.
const REQUEST_TIMEOUT: Duration = Duration::from_secs(25);
const HISTORY_ITEMS: usize = 20;

pub struct Account {
    client: Crunchyroll,
    session: Session,
}

impl Account {
    /// Logs in with the site cookie, new or stored. The library renews this kind of session by itself.
    /// Sessions from `login_with_refresh_token*` are refused on renewal (HTTP 400), so they are not used.
    pub async fn open(session: Session) -> Result<(Self, Profile), ErrorCode> {
        limited(async {
            let device = DeviceIdentifier {
                device_id: session.device_id.clone(),
                device_type: "Chrome on Windows".into(),
                device_name: None,
            };
            let client = Crunchyroll::builder().login_with_etp_rt(&session.token, device).await.map_err(code)?;
            let id = client.profile_id().await;
            if id.is_empty() {
                return Err(ErrorCode::InvalidResponse);
            }
            let profiles = client.profiles().await.map_err(code)?.profiles;
            let name = profiles.into_iter().find(|profile| profile.profile_id == id).map(|profile| profile.profile_name);
            let mut account = Self { client, session };
            account.renewed_session().await;
            Ok((account, Profile { id, name: name.unwrap_or_default() }))
        })
        .await
    }

    pub fn session(&self) -> &Session {
        &self.session
    }

    /// Latest entries, plus the session when its token changed since the last call.
    pub async fn history(&mut self) -> Result<(Vec<HistoryItem>, Option<Session>), ErrorCode> {
        limited(async {
            let mut pages = self.client.watch_history();
            pages.page_size(HISTORY_ITEMS as u32);
            let mut entries = Vec::with_capacity(HISTORY_ITEMS);
            while entries.len() < HISTORY_ITEMS
                && let Some(entry) = pages.next().await
            {
                entries.push(entry.map_err(code)?);
            }
            let items = convert(&entries)?;
            Ok((items, self.renewed_session().await))
        })
        .await
    }

    async fn renewed_session(&mut self) -> Option<Session> {
        match self.client.session_token().await {
            SessionToken::EtpRt(token) if token != self.session.token => {
                self.session.token = token;
                Some(self.session.clone())
            }
            _ => None,
        }
    }
}

fn code(error: Error) -> ErrorCode {
    error_code(&error)
}

/// Always produces an answer: the library panics on some malformed responses, and without an answer the
/// application would wait for the login forever.
pub async fn answered<T: Send + 'static>(
    work: impl Future<Output = Result<T, ErrorCode>> + Send + 'static,
) -> Result<T, ErrorCode> {
    tokio::spawn(work).await.unwrap_or(Err(ErrorCode::InvalidResponse))
}

async fn limited<T>(work: impl Future<Output = Result<T, ErrorCode>>) -> Result<T, ErrorCode> {
    tokio::time::timeout(REQUEST_TIMEOUT, work).await.unwrap_or(Err(ErrorCode::Network))
}
