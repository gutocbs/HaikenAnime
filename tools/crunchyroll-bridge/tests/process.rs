use serde_json::{Value, json};
use std::io::{BufRead, BufReader, Write};
use std::process::{Child, ChildStdin, ChildStdout, Command, Stdio};
use std::time::{Duration, Instant};

struct Bridge {
    process: Child,
    input: Option<ChildStdin>,
    output: BufReader<ChildStdout>,
}

impl Bridge {
    fn start() -> Self {
        let mut process = Command::new(env!("CARGO_BIN_EXE_crunchyroll-bridge"))
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .spawn()
            .unwrap();
        let input = process.stdin.take();
        let output = BufReader::new(process.stdout.take().unwrap());
        Self { process, input, output }
    }

    fn send(&mut self, line: &str) {
        writeln!(self.input.as_mut().unwrap(), "{line}").unwrap();
    }

    fn receive(&mut self) -> Value {
        let mut line = String::new();
        self.output.read_line(&mut line).unwrap();
        serde_json::from_str(&line).unwrap()
    }

    fn exits_cleanly(&mut self) -> bool {
        let start = Instant::now();
        while start.elapsed() < Duration::from_secs(2) {
            if let Some(status) = self.process.try_wait().unwrap() {
                return status.success();
            }
            std::thread::sleep(Duration::from_millis(10));
        }
        false
    }
}

impl Drop for Bridge {
    fn drop(&mut self) {
        let _ = self.process.kill();
        let _ = self.process.wait();
    }
}

#[test]
fn hello_reports_protocol_one() {
    let mut bridge = Bridge::start();
    bridge.send(r#"{"id":1,"method":"hello"}"#);

    assert_eq!(bridge.receive(), json!({"id": 1, "result": {"protocol": 1, "version": env!("CARGO_PKG_VERSION")}}));
}

#[test]
fn history_before_login_is_not_authenticated() {
    let mut bridge = Bridge::start();
    bridge.send(r#"{"id":2,"method":"history"}"#);

    assert_eq!(bridge.receive(), json!({"id": 2, "error": {"code": "not_authenticated"}}));
}

#[test]
fn invalid_line_does_not_stop_the_process() {
    let mut bridge = Bridge::start();
    bridge.send("not json");
    bridge.send(r#"{"id":3,"method":"nope"}"#);
    bridge.send(r#"{"id":4,"method":"hello"}"#);

    assert_eq!(bridge.receive(), json!({"id": 3, "error": {"code": "internal"}}));
    assert_eq!(bridge.receive()["id"], 4);
}

#[test]
fn closing_stdin_ends_the_process() {
    let mut bridge = Bridge::start();
    bridge.input = None;

    assert!(bridge.exits_cleanly());
}

#[test]
fn shutdown_ends_the_process() {
    let mut bridge = Bridge::start();
    bridge.send(r#"{"id":5,"method":"shutdown"}"#);

    assert!(bridge.exits_cleanly());
}

#[test]
fn cancelling_without_a_login_is_accepted() {
    let mut bridge = Bridge::start();
    bridge.send(r#"{"id":6,"method":"cancelLogin"}"#);

    assert_eq!(bridge.receive(), json!({"id": 6, "result": {}}));
}

#[cfg(not(windows))]
#[test]
fn login_needs_the_windows_webview() {
    let mut bridge = Bridge::start();
    bridge.send(r#"{"id":7,"method":"login"}"#);

    assert_eq!(bridge.receive(), json!({"id": 7, "error": {"code": "webview_unavailable"}}));
}
