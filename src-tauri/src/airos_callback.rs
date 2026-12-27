//! Short-lived loopback receiver for the air/OS sign-in window.
use reqwest::Url;
use std::{
    ffi::{CStr, CString, c_char},
    io::{ErrorKind, Read, Write},
    net::{TcpListener, TcpStream},
    time::{Duration, Instant},
};

pub const DEFAULT_URI: &str = "http://127.0.0.1:53683/callback";

struct Receiver {
    listener: TcpListener,
    state: String,
    pending: Option<(TcpStream, Instant, Vec<u8>)>,
}

fn callback(headers: &str, state: &str) -> Option<String> {
    let mut lines = headers.lines();
    let path = lines
        .next()?
        .strip_prefix("GET /callback?")?
        .strip_suffix(" HTTP/1.1")?;
    let mut hosts = lines.filter_map(|line| {
        let (name, value) = line.split_once(':')?;
        name.eq_ignore_ascii_case("Host").then(|| value.trim())
    });
    if hosts.next()? != "127.0.0.1:53683" || hosts.next().is_some() {
        return None;
    }
    let url = Url::parse(&format!("{DEFAULT_URI}?{path}")).ok()?;
    let mut states = url.query_pairs().filter(|(k, _)| k == "state");
    if states.next()?.1 != state
        || states.next().is_some()
        || url.fragment().is_some()
        || !url
            .query_pairs()
            .any(|(k, v)| (k == "code" || k == "error") && !v.is_empty())
    {
        return None;
    }
    Some(url.to_string())
}

impl Receiver {
    fn poll(&mut self) -> Option<String> {
        if self.pending.is_none() {
            let (stream, _) = self.listener.accept().ok()?;
            stream.set_nonblocking(true).ok()?;
            self.pending = Some((stream, Instant::now(), Vec::new()));
        }
        let (mut stream, start, mut data) = self.pending.take()?;
        let mut buffer = [0; 8192];
        if start.elapsed() > Duration::from_secs(2) {
            return None;
        }
        match stream.read(&mut buffer) {
            Ok(0) => return None,
            Ok(n) => data.extend_from_slice(&buffer[..n]),
            Err(e) if e.kind() == ErrorKind::WouldBlock => {}
            Err(_) => return None,
        }
        if data.len() > 16384 {
            return None;
        }
        if !data.windows(4).any(|w| w == b"\r\n\r\n") {
            self.pending = Some((stream, start, data));
            return None;
        }
        let url = callback(std::str::from_utf8(&data).ok()?, &self.state);
        let (status, text) = if url.is_some() {
            (
                "200 OK",
                "Return to Seaglass to check your sign-in. You can close this tab.",
            )
        } else {
            (
                "400 Bad Request",
                "This link does not match the current sign-in.",
            )
        };
        let _ = write!(
            stream,
            "HTTP/1.1 {status}\r\nContent-Type: text/plain\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\n\r\n{text}"
        );
        url
    }
}

// These handles are owned and polled exclusively by the sign-in window looper.
#[unsafe(no_mangle)]
unsafe extern "C" fn sg_listen(state: *const c_char) -> *mut Receiver {
    let state = unsafe { CStr::from_ptr(state) }
        .to_string_lossy()
        .into_owned();
    if !state.is_empty()
        && let Ok(listener) = TcpListener::bind(("127.0.0.1", 53683))
        && listener.set_nonblocking(true).is_ok()
    {
        return Box::into_raw(Box::new(Receiver {
            listener,
            state,
            pending: None,
        }));
    }
    std::ptr::null_mut()
}

#[unsafe(no_mangle)]
unsafe extern "C" fn sg_poll(receiver: *mut Receiver) -> *mut c_char {
    unsafe { &mut *receiver }
        .poll()
        .and_then(|url| CString::new(url).ok())
        .map_or(std::ptr::null_mut(), CString::into_raw)
}

#[unsafe(no_mangle)]
unsafe extern "C" fn sg_close(receiver: *mut Receiver) {
    drop(unsafe { Box::from_raw(receiver) });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn only_accept_current_loopback_callback() {
        let req =
            "GET /callback?code=example&state=current HTTP/1.1\r\nHost: 127.0.0.1:53683\r\n\r\n";
        assert_eq!(
            callback(req, "current").unwrap(),
            format!("{DEFAULT_URI}?code=example&state=current")
        );
        assert!(callback(req, "stale").is_none());
        for wrong in [
            req.replace("127.0.0.1", "localhost"),
            req.replace("GET", "POST"),
            req.replace("/callback?", "/other?"),
            req.replace("current", "current&state=other"),
        ] {
            assert!(callback(&wrong, "current").is_none());
        }
    }
}
