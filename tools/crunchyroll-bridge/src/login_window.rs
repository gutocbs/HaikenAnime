//! Crunchyroll's own site in a window. Only the `etp_rt` and `device_id` cookies are read.

use crate::protocol::{ErrorCode, Session};
use std::time::{Duration, Instant};
use tao::dpi::LogicalSize;
use tao::event::{Event, StartCause, WindowEvent};
use tao::event_loop::{ControlFlow, EventLoop, EventLoopBuilder, EventLoopWindowTarget};
use tao::window::{Window, WindowBuilder};
use tokio::sync::oneshot;
use wry::{WebView, WebViewBuilder};

const SITE: &str = "https://www.crunchyroll.com/";
const LOGIN: &str = "https://www.crunchyroll.com/login";
const COOKIE_INTERVAL: Duration = Duration::from_secs(1);

pub type Reply = oneshot::Sender<Result<Session, ErrorCode>>;

pub enum Command {
    Open(Reply),
    Cancel,
}

struct LoginWindow {
    // Declared before the window it lives in, so it is dropped first.
    page: WebView,
    window: Window,
    session: Option<Session>,
    reply: Reply,
}

impl LoginWindow {
    fn open(target: &EventLoopWindowTarget<Command>, reply: Reply) -> Option<Self> {
        let window = WindowBuilder::new()
            .with_title("Entre na sua conta Crunchyroll")
            .with_inner_size(LogicalSize::new(560.0, 780.0))
            .build(target);
        let opened = window.ok().and_then(|window| {
            // Private mode: the site login is not kept in this window's data folder.
            let page = WebViewBuilder::new().with_incognito(true).with_url(LOGIN).build(&window).ok()?;
            Some((page, window))
        });
        let Some((page, window)) = opened else {
            let _ = reply.send(Err(ErrorCode::WebviewUnavailable));
            return None;
        };
        window.set_focus();
        Some(Self { page, window, session: None, reply })
    }

    fn read_cookies(&mut self) {
        // During the login the page is on sso.crunchyroll.com and the cookies are not final.
        if !self.page.url().is_ok_and(|url| url.starts_with(SITE)) {
            return;
        }
        let cookies = self.page.cookies_for_url(SITE).unwrap_or_default();
        let value = |name: &str| {
            let cookie = cookies.iter().find(|cookie| cookie.name() == name)?;
            Some(cookie.value().to_string()).filter(|value| !value.is_empty())
        };
        // Always the newest pair: choosing a profile may replace the cookie.
        if let (Some(token), Some(device_id)) = (value("etp_rt"), value("device_id")) {
            if self.session.is_none() {
                self.window.set_title("Escolha o perfil e feche esta janela");
            }
            self.session = Some(Session { token, device_id });
        }
    }

    fn finish(self) {
        let _ = self.reply.send(self.session.ok_or(ErrorCode::LoginCancelled));
    }
}

pub fn event_loop() -> EventLoop<Command> {
    EventLoopBuilder::with_user_event().build()
}

/// Owns the main thread; the process ends when the standard input closes.
pub fn run(event_loop: EventLoop<Command>) -> ! {
    let mut login: Option<LoginWindow> = None;
    event_loop.run(move |event, target, flow| {
        match event {
            Event::UserEvent(Command::Open(reply)) if login.is_some() => {
                let _ = reply.send(Err(ErrorCode::Internal));
            }
            Event::UserEvent(Command::Open(reply)) => login = LoginWindow::open(target, reply),
            Event::UserEvent(Command::Cancel) => {
                if let Some(window) = login.take() {
                    let _ = window.reply.send(Err(ErrorCode::LoginCancelled));
                }
            }
            Event::WindowEvent { event: WindowEvent::CloseRequested, .. } => {
                if let Some(mut window) = login.take() {
                    window.read_cookies();
                    window.finish();
                }
            }
            Event::NewEvents(StartCause::ResumeTimeReached { .. }) => {
                if let Some(window) = &mut login {
                    window.read_cookies();
                }
            }
            _ => return,
        }
        *flow = match login {
            Some(_) => ControlFlow::WaitUntil(Instant::now() + COOKIE_INTERVAL),
            None => ControlFlow::Wait,
        };
    })
}
