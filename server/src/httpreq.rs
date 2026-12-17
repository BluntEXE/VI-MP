//! `PerformHttpRequest` for the server's scripts: an HTTP request made off the tick, its answer handed back to the
//! resource that asked at a later tick (script.rs calls `__vimp_http_done` there).
//!
//! Std only, as the masterlist heartbeat (master.rs): curl (Windows' own, or the system's) makes the request on a
//! thread of its own, so the server never waits for the network. Nothing goes through a shell: every part is one
//! argument, the URL is given with `--url`, the body goes in on curl's stdin, and the answer's headers come back in
//! a file of their own (`-D`), so a body can never be read as headers.
//!
//! Limits, so a script cannot hold the server or its memory: http and https only (also after a redirect, at most 5),
//! a URL of `MAX_URL` bytes, a body sent of `MAX_BODY_OUT`, an answer kept to `MAX_BODY_IN` (cut, and said so), a
//! timeout of 1 to 60 s (30 by default), at most `MAX_IN_FLIGHT` requests at once on the server, and headers
//! without line breaks.

use std::io::{Read, Write};
use std::process::Stdio;
use std::sync::mpsc::{channel, Receiver, Sender};
use std::time::Duration;

pub const MAX_URL: usize = 4096;
pub const MAX_BODY_OUT: usize = 1 << 20;
pub const MAX_BODY_IN: usize = 4 << 20;
pub const MAX_HEADERS: usize = 64;
pub const MAX_IN_FLIGHT: usize = 32;
pub const DEFAULT_TIMEOUT_MS: u64 = 30_000;
const METHODS: [&str; 7] = ["GET", "POST", "PUT", "PATCH", "DELETE", "HEAD", "OPTIONS"];

/// What a script asks for.
#[derive(Debug, Clone, PartialEq)]
pub struct Request {
    pub url: String,
    pub method: String,
    pub body: Vec<u8>,
    pub headers: Vec<(String, String)>,
    pub timeout_ms: u64,
}

/// What came back. `status` 0: no answer at all (`error` says why).
#[derive(Debug, Clone, PartialEq, Default)]
pub struct Response {
    pub status: u16,
    pub body: Vec<u8>,
    pub headers: Vec<(String, String)>,
    pub error: Option<String>,
    /// The answer was longer than MAX_BODY_IN and was cut there.
    pub cut: bool,
}

/// The checks on a request, before anything runs. `Err` says what is wrong, for the script's error.
pub fn check(r: &mut Request) -> Result<(), String> {
    let u = r.url.trim();
    let lower = u.to_ascii_lowercase();
    if !(lower.starts_with("http://") || lower.starts_with("https://")) || u.len() <= 8 {
        return Err("only http:// and https:// addresses".into());
    }
    if u.len() > MAX_URL || u.chars().any(|c| c.is_whitespace() || c.is_control()) {
        return Err(format!("the address is longer than {MAX_URL} bytes or has spaces"));
    }
    r.url = u.to_string();
    r.method = if r.method.trim().is_empty() { "GET".into() } else { r.method.trim().to_ascii_uppercase() };
    if !METHODS.contains(&r.method.as_str()) {
        return Err(format!("method {} is not one of {}", r.method, METHODS.join(", ")));
    }
    if r.body.len() > MAX_BODY_OUT {
        return Err(format!("the body is over {} bytes", MAX_BODY_OUT));
    }
    if r.headers.len() > MAX_HEADERS {
        return Err(format!("more than {MAX_HEADERS} headers"));
    }
    for (k, v) in &r.headers {
        let bad_name = k.is_empty() || k.len() > 256 || !k.bytes().all(|b| b.is_ascii_graphic() && b != b':');
        if bad_name || v.len() > 8192 || v.chars().any(|c| c == '\r' || c == '\n' || c == '\0') {
            return Err(format!("header {k:?} is not a valid name and value"));
        }
    }
    r.timeout_ms = if r.timeout_ms == 0 { DEFAULT_TIMEOUT_MS } else { r.timeout_ms.clamp(1000, 60_000) };
    Ok(())
}

/// curl's arguments for a checked request: the answer's headers go to `headers_file`, its body to stdout and the
/// status on a last line after it; the body sent, if any, goes in on stdin.
pub fn args(r: &Request, headers_file: &str) -> Vec<String> {
    let secs = (r.timeout_ms as f64 / 1000.0).to_string();
    let mut a: Vec<String> = ["-sS", "-L", "--max-redirs", "5", "--proto", "=http,https", "--proto-redir", "=http,https"]
        .iter()
        .map(|s| s.to_string())
        .collect();
    a.extend(["--max-time".into(), secs, "-w".into(), "\n%{http_code}".into(), "-D".into(), headers_file.into()]);
    if r.method == "HEAD" {
        a.push("--head".into());
    } else {
        a.extend(["-X".into(), r.method.clone()]);
    }
    let mut agent = false;
    for (k, v) in &r.headers {
        agent |= k.eq_ignore_ascii_case("user-agent");
        a.extend(["-H".into(), format!("{k}: {v}")]);
    }
    if !agent {
        a.extend(["-A".into(), format!("VI-MP-server/{}", env!("CARGO_PKG_VERSION"))]);
    }
    if !r.body.is_empty() {
        a.extend(["--data-binary".into(), "@-".into()]);
    }
    a.extend(["--url".into(), r.url.clone()]);
    a
}

/// The body and the status from stdout (`-w "\n%{http_code}"`: the status on its own last line).
pub fn split_out(out: &[u8]) -> (u16, Vec<u8>) {
    match out.iter().rposition(|&b| b == b'\n') {
        Some(i) => (String::from_utf8_lossy(&out[i + 1..]).trim().parse().unwrap_or(0), out[..i].to_vec()),
        None => (String::from_utf8_lossy(out).trim().parse().unwrap_or(0), Vec::new()),
    }
}

/// The headers curl wrote (`-D`): one block per answer (a redirect's and a `100 Continue` first); the last one's.
pub fn last_headers(raw: &[u8]) -> Vec<(String, String)> {
    let text = String::from_utf8_lossy(raw).replace("\r\n", "\n");
    text.split("\n\n")
        .filter(|b| b.starts_with("HTTP/"))
        .last()
        .map(|b| header_lines(b.as_bytes()))
        .unwrap_or_default()
}

/// The status line's code in the last header block (for an answer cut before curl printed its status).
fn last_status(raw: &[u8]) -> u16 {
    let text = String::from_utf8_lossy(raw).replace("\r\n", "\n");
    text.split("\n\n")
        .filter(|b| b.starts_with("HTTP/"))
        .last()
        .and_then(|b| b.split_whitespace().nth(1).and_then(|s| s.parse().ok()))
        .unwrap_or(0)
}

fn header_lines(block: &[u8]) -> Vec<(String, String)> {
    String::from_utf8_lossy(block)
        .lines()
        .skip(1) // the status line
        .filter_map(|l| l.split_once(':'))
        .map(|(k, v)| (k.trim().to_string(), v.trim().to_string()))
        .filter(|(k, _)| !k.is_empty())
        .collect()
}

/// Runs one checked request and waits for it (the thread's job).
pub fn run(r: &Request) -> Response {
    static NEXT: std::sync::atomic::AtomicU64 = std::sync::atomic::AtomicU64::new(0);
    let n = NEXT.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
    let headers_path = std::env::temp_dir().join(format!("vimp-http-{}-{n}.txt", std::process::id()));
    let answer = run_with(r, &headers_path);
    let _ = std::fs::remove_file(&headers_path);
    answer
}

fn run_with(r: &Request, headers_path: &std::path::Path) -> Response {
    let mut cmd = crate::master::curl();
    let child = cmd
        .args(args(r, &headers_path.to_string_lossy()))
        .stdin(if r.body.is_empty() { Stdio::null() } else { Stdio::piped() })
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn();
    let mut child = match child {
        Ok(c) => c,
        Err(e) => return Response { error: Some(format!("cannot run curl ({e})")), ..Default::default() },
    };
    if let Some(mut stdin) = child.stdin.take() {
        let _ = stdin.write_all(&r.body);
    }
    // The body, kept to MAX_BODY_IN plus room for the status line.
    let keep = MAX_BODY_IN + 16;
    let mut out = Vec::new();
    let mut cut = false;
    if let Some(stdout) = child.stdout.take() {
        let _ = stdout.take(keep as u64 + 1).read_to_end(&mut out);
        if out.len() > keep {
            cut = true;
            let _ = child.kill();
        }
    }
    let mut err = String::new();
    if let Some(mut stderr) = child.stderr.take() {
        let _ = stderr.read_to_string(&mut err);
    }
    let _ = child.wait();
    let raw_headers = std::fs::read(headers_path).unwrap_or_default();
    let headers = last_headers(&raw_headers);
    if cut {
        out.truncate(MAX_BODY_IN);
        let error = Some(format!("the answer was over {MAX_BODY_IN} bytes: cut"));
        return Response { status: last_status(&raw_headers), body: out, headers, error, cut };
    }
    let (status, body) = split_out(&out);
    let error = if status == 0 {
        let e = err.trim();
        Some(if e.is_empty() { "no answer".to_string() } else { e.trim_start_matches("curl: ").to_string() })
    } else {
        None
    };
    Response { status, body, headers, error, cut }
}

/// The requests in flight, and their answers as they come.
pub struct Jobs {
    tx: Sender<(String, i64, Response)>,
    rx: Receiver<(String, i64, Response)>,
    in_flight: usize,
}

impl Default for Jobs {
    fn default() -> Self {
        let (tx, rx) = channel();
        Jobs { tx, rx, in_flight: 0 }
    }
}

impl Jobs {
    /// Starts a checked request for resource `res` (its ticket `id`). `Err` when too many are in flight.
    pub fn start(&mut self, res: &str, id: i64, r: Request) -> Result<(), String> {
        if self.in_flight >= MAX_IN_FLIGHT {
            return Err(format!("{MAX_IN_FLIGHT} requests are already waiting for an answer"));
        }
        self.in_flight += 1;
        let tx = self.tx.clone();
        let res = res.to_string();
        std::thread::Builder::new()
            .name("http-request".into())
            .spawn(move || {
                let answer = run(&r);
                let _ = tx.send((res, id, answer));
            })
            .map(|_| ())
            .map_err(|e| {
                self.in_flight -= 1;
                format!("cannot start a thread ({e})")
            })
    }

    /// The answers that came since the last call.
    pub fn done(&mut self) -> Vec<(String, i64, Response)> {
        let got: Vec<_> = self.rx.try_iter().collect();
        self.in_flight = self.in_flight.saturating_sub(got.len());
        got
    }

    /// Waits for the answers in flight, for tests.
    pub fn wait_all(&mut self, timeout: Duration) -> Vec<(String, i64, Response)> {
        let mut got = self.done();
        let until = std::time::Instant::now() + timeout;
        while self.in_flight > 0 && std::time::Instant::now() < until {
            if let Ok(x) = self.rx.recv_timeout(Duration::from_millis(50)) {
                self.in_flight -= 1;
                got.push(x);
            }
        }
        got
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn req(url: &str) -> Request {
        Request { url: url.into(), method: String::new(), body: vec![], headers: vec![], timeout_ms: 0 }
    }

    #[test]
    fn checks() {
        let mut r = req(" https://example.com/x ");
        assert!(check(&mut r).is_ok());
        assert_eq!((r.url.as_str(), r.method.as_str(), r.timeout_ms), ("https://example.com/x", "GET", DEFAULT_TIMEOUT_MS));
        assert!(check(&mut req("file:///etc/passwd")).is_err());
        assert!(check(&mut req("ftp://x.y")).is_err());
        assert!(check(&mut req("https://a b.c")).is_err());
        let mut r = req("https://x.y");
        r.method = "TRACE".into();
        assert!(check(&mut r).is_err());
        let mut r = req("https://x.y");
        r.headers = vec![("X-A".into(), "1\r\nX-B: 2".into())];
        assert!(check(&mut r).is_err(), "a header cannot smuggle another");
        let mut r = req("https://x.y");
        r.headers = vec![("Bad Name".into(), "1".into())];
        assert!(check(&mut r).is_err());
        let mut r = req("https://x.y");
        r.timeout_ms = 999_999;
        check(&mut r).unwrap();
        assert_eq!(r.timeout_ms, 60_000);
        let mut r = req("https://x.y");
        r.body = vec![0; MAX_BODY_OUT + 1];
        assert!(check(&mut r).is_err());
    }

    #[test]
    fn curl_arguments() {
        let mut r = req("https://x.y/-o/etc");
        r.method = "post".into();
        r.body = b"{}".to_vec();
        r.headers = vec![("Content-Type".into(), "application/json".into())];
        check(&mut r).unwrap();
        let a = args(&r, "h.txt");
        assert_eq!(a[a.len() - 2..], ["--url".to_string(), "https://x.y/-o/etc".to_string()], "the URL is never read as an option");
        assert!(a.windows(2).any(|w| w == ["-X", "POST"]));
        assert!(a.windows(2).any(|w| w == ["--data-binary", "@-"]));
        assert!(a.windows(2).any(|w| w == ["-H", "Content-Type: application/json"]));
        assert!(a.iter().any(|x| x == "-A"), "a user agent of our own");
        let mut r = req("http://x.y");
        r.headers = vec![("User-Agent".into(), "mine".into())];
        check(&mut r).unwrap();
        let a = args(&r, "h.txt");
        assert!(!a.iter().any(|x| x == "-A") && !a.iter().any(|x| x == "--data-binary"));
        assert!(a.windows(2).any(|w| w == ["-D", "h.txt"]));
    }

    #[test]
    fn parses_answers() {
        let raw = b"HTTP/1.1 301 Moved\r\nLocation: /b\r\n\r\nHTTP/2 200\r\ncontent-type: application/json\r\nx-a: 1\r\n\r\n";
        assert_eq!(
            last_headers(raw),
            vec![("content-type".to_string(), "application/json".to_string()), ("x-a".to_string(), "1".to_string())]
        );
        assert_eq!(last_status(raw), 200);
        assert_eq!(last_headers(b"HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 404 Not Found\r\nA: b\r\n\r\n").len(), 1);
        assert_eq!(split_out(b"{\"ok\":true}\n200"), (200, b"{\"ok\":true}".to_vec()));
        assert_eq!(split_out(b"\n204"), (204, vec![]));
        assert_eq!(split_out(b"\n000"), (0, vec![]));
        assert_eq!(split_out(b"HTTP/1.1 fake\r\n\r\nline\n\n200").1, b"HTTP/1.1 fake\r\n\r\nline\n", "a body is never read as headers");
    }

    #[test]
    fn too_many_at_once() {
        let mut j = Jobs::default();
        j.in_flight = MAX_IN_FLIGHT;
        let mut r = req("http://127.0.0.1:9/");
        check(&mut r).unwrap();
        assert!(j.start("res", 1, r).is_err());
    }
}
