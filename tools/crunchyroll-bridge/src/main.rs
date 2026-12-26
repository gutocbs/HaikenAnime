//! HaikenAnime's connection to Crunchyroll. Reads requests from stdin and answers on stdout.
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

use crunchyroll_bridge::protocol::{
    Call, ErrorCode, PROTOCOL_VERSION, Request, Session, error_line, parse_request, result_line,
};
use crunchyroll_bridge::session::{Account, answered};
use serde_json::{Value, json};
use std::io::{BufRead, Write};
use std::sync::Arc;
use tokio::runtime::Runtime;
use tokio::sync::{Mutex, oneshot};

#[cfg(windows)]
use crunchyroll_bridge::login_window::{self, Command};
#[cfg(windows)]
type Windows = tao::event_loop::EventLoopProxy<Command>;
#[cfg(not(windows))]
type Windows = ();

type LoginReply = oneshot::Receiver<Result<Session, ErrorCode>>;

struct Bridge {
    account: Mutex<Option<Account>>,
    #[cfg_attr(not(windows), allow(dead_code))]
    windows: Windows,
}

fn main() {
    #[cfg(windows)]
    {
        let event_loop = login_window::event_loop();
        let windows = event_loop.create_proxy();
        std::thread::spawn(move || read_requests(windows));
        login_window::run(event_loop)
    }
    #[cfg(not(windows))]
    read_requests(())
}

/// Ends the process on "shutdown" or when the application goes away, whatever else is running.
fn read_requests(windows: Windows) {
    let runtime = Runtime::new().expect("the async runtime must start");
    let bridge = Arc::new(Bridge { account: Mutex::new(None), windows });
    for line in std::io::stdin().lock().lines() {
        let Ok(line) = line else { break };
        match parse_request(&line) {
            Ok(Request { call: Call::Shutdown, .. }) => break,
            Ok(request) => {
                let bridge = bridge.clone();
                // Window commands are sent from here, so a cancellation never overtakes its login.
                let login = match request.call {
                    Call::Login => Some(bridge.open_login()),
                    _ => None,
                };
                if request.call == Call::CancelLogin {
                    bridge.cancel_login();
                }
                runtime.spawn(async move {
                    write_line(&match answered(async move { bridge.answer(request.call, login).await }).await {
                        Ok(result) => result_line(request.id, result),
                        Err(code) => error_line(request.id, code),
                    });
                });
            }
            Err(Some(id)) => write_line(&error_line(id, ErrorCode::Internal)),
            Err(None) => {}
        }
    }
    std::process::exit(0);
}

fn write_line(line: &str) {
    let mut output = std::io::stdout().lock();
    // A failed write means the application is gone; closing stdin ends the process.
    let _ = writeln!(output, "{line}").and_then(|()| output.flush());
}

impl Bridge {
    async fn answer(&self, call: Call, login: Option<LoginReply>) -> Result<Value, ErrorCode> {
        match call {
            Call::Hello => Ok(json!({ "protocol": PROTOCOL_VERSION, "version": env!("CARGO_PKG_VERSION") })),
            Call::Login => {
                let reply = login.ok_or(ErrorCode::Internal)?;
                self.open(reply.await.unwrap_or(Err(ErrorCode::Internal))?).await
            }
            Call::Resume { session } => self.open(session).await,
            Call::History => {
                let mut account = self.account.lock().await;
                let account = account.as_mut().ok_or(ErrorCode::NotAuthenticated)?;
                let (items, session) = account.history().await?;
                Ok(json!({ "items": items, "session": session }))
            }
            // Already handled by the reader.
            Call::CancelLogin | Call::Shutdown => Ok(json!({})),
        }
    }

    async fn open(&self, session: Session) -> Result<Value, ErrorCode> {
        let (account, profile) = Account::open(session).await?;
        let result = json!({ "session": account.session(), "profile": profile });
        *self.account.lock().await = Some(account);
        Ok(result)
    }

    /// The receiver fails when the window thread is gone.
    fn open_login(&self) -> LoginReply {
        let (reply, answer) = oneshot::channel();
        #[cfg(windows)]
        let _ = self.windows.send_event(Command::Open(reply));
        #[cfg(not(windows))]
        let _ = reply.send(Err(ErrorCode::WebviewUnavailable));
        answer
    }

    fn cancel_login(&self) {
        #[cfg(windows)]
        let _ = self.windows.send_event(Command::Cancel);
    }
}
