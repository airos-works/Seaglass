//! Synchronous adapter used on the air/OS service looper only.
use super::{TidalError, manifest, models::StreamSource};
use crate::airos_callback::DEFAULT_URI;
use base64::{Engine, engine::general_purpose::URL_SAFE_NO_PAD};
use reqwest::Url;
use serde_json::{Value, json};
use sha2::{Digest, Sha256};
#[cfg(not(test))]
use std::ffi::{CString, c_char};
use std::{
    cell::RefCell,
    time::{Duration, Instant},
};

type Result<T> = std::result::Result<T, &'static str>;
const REDIRECT: &str = "https://tidal.com/android/login/auth";
const LOGIN: &str = "Sign in to search and open your library.";
const INVALID: &str = "Unexpected service response.";
const DRM: &str = "This track is protected and cannot be played.";
const TOKEN: &str = "https://auth.tidal.com/v1/oauth2/token";

#[cfg(not(test))]
unsafe extern "C" {
    fn sg_https(
        url: *const c_char,
        auth: *const c_char,
        post: *const c_char,
        out: *mut u8,
        max: usize,
    ) -> i32;
}

#[cfg(not(test))]
fn request(url: &str, access: &str, form: &str) -> Result<Value> {
    let c = |s: &str| CString::new(s).map_err(|_| INVALID);
    if access.contains(['\r', '\n']) {
        return Err(INVALID);
    }
    let mut buf = vec![0; 4 * 1024 * 1024];
    let n = unsafe {
        sg_https(
            c(url)?.as_ptr(),
            c(access)?.as_ptr(),
            c(form)?.as_ptr(),
            buf.as_mut_ptr(),
            buf.len(),
        )
    };
    match n {
        -401 | -403 => Err("Access denied. Check your account and sign in again."),
        -429 => Err("Too many requests. Try again later."),
        -400 => Err("Request refused. Check your sign-in details."),
        1.. => serde_json::from_slice(&buf[..n as usize]).map_err(|_| INVALID),
        _ => Err("Could not reach the service. Check the network and system clock."),
    }
}

#[cfg(test)]
fn request(endpoint: &str, access: &str, post: &str) -> Result<Value> {
    if endpoint == TOKEN {
        assert!(post.contains("client_id=fixture"));
        if post.contains("grant_type=authorization_code") {
            if post.contains("localhost") {
                assert!(post.contains("client_secret=test-only"));
                assert!(post.contains("scope=user.read+collection.read"));
                assert!(!post.contains("client_unique_key"));
                assert!(!post.contains("r_usr"));
            } else {
                assert!(!post.contains("client_secret"));
            }
        }
        assert!(
            post.contains("code=test-code") && post.contains("code_verifier=")
                || post.contains("refresh_token=test-refresh")
        );
        return Ok(
            json!({"access_token":"fixture","refresh_token":"test-refresh","expires_in":3600}),
        );
    }
    assert_eq!(access, "fixture");
    let u = Url::parse(endpoint).unwrap();
    if u.host_str() == Some("openapi.tidal.com") {
        return match u.path() {
            "/v2/users/me" => Ok(json!({"data":{"id":"42","attributes":{"country":"AU"}}})),
            "/v2/userCollectionTracks/me/relationships/items" => Ok(
                json!({"data":[{"type":"tracks","id":"123"}],"included":[{"id":"123","type":"tracks","attributes":{"title":"Glass"}}]}),
            ),
            "/v2/userCollectionPlaylists/me/relationships/items" => Ok(
                json!({"data":[{"type":"playlists","id":"abc-123"}],"included":[{"id":"abc-123","type":"playlists","attributes":{"name":"Favorites"}}]}),
            ),
            _ => Err(INVALID),
        };
    }
    assert_eq!(u.host_str(), Some("api.tidal.com"));
    if u.path() == "/v1/sessions" {
        return Ok(json!({"userId":42,"countryCode":"AU"}));
    }
    assert!(
        u.query_pairs()
            .any(|(k, v)| k == "countryCode" && v == "AU")
    );
    match u.path() {
        "/v1/users/42/favorites/tracks" => {
            Ok(json!({"items":[{"item":{"id":732,"title":"Tide"}}]}))
        }
        "/v1/albums/10/tracks" => Ok(json!({"items":[{"id":455,"title":"Glass"}]})),
        _ => Err(INVALID),
    }
}

#[derive(Default)]
struct Session {
    client: String,
    callback: String,
    state: String,
    secret: String,
    profile_only: bool,
    verifier: String,
    unique: String,
    access: String,
    refresh: String,
    country: String,
    user: u64,
    expiry: Option<Instant>,
}
thread_local! {static SESSION:RefCell<Session>=RefCell::default();}

fn url(base: &str, pairs: &[(&str, &str)]) -> Result<Url> {
    Url::parse_with_params(base, pairs).map_err(|_| INVALID)
}
fn field<'a>(value: &'a Value, key: &str) -> Result<&'a str> {
    value[key].as_str().filter(|s| !s.is_empty()).ok_or(INVALID)
}
impl Session {
    fn scopes(&self) -> &'static str {
        if self.profile_only {
            "user.read"
        } else {
            "user.read collection.read"
        }
    }

    fn begin(&mut self, id: &str, callback: &str) -> Result<Value> {
        if id.trim().is_empty() || id.contains(char::is_whitespace) || id.contains('@') {
            return Err("Enter an app client ID without spaces.");
        }
        let callback = if callback.is_empty() {
            DEFAULT_URI
        } else {
            callback
        };
        let bad = "Use a registered HTTPS or loopback redirect URI.";
        let uri = Url::parse(callback).map_err(|_| bad)?;
        let loopback = uri.scheme() == "http"
            && matches!(uri.host_str(), Some("127.0.0.1" | "[::1]" | "localhost"));
        if !(uri.scheme() == "https" || loopback)
            || !uri.username().is_empty()
            || uri.password().is_some()
            || uri.query().is_some()
            || uri.fragment().is_some()
            || callback.contains(char::is_whitespace)
            || callback.contains('\\')
        {
            return Err(bad);
        }
        self.callback = callback.into();
        self.client = id.into();
        self.state = URL_SAFE_NO_PAD.encode(rand::random::<[u8; 24]>());
        self.verifier = URL_SAFE_NO_PAD.encode(rand::random::<[u8; 32]>());
        self.unique = format!("{:016x}", rand::random::<u64>());
        let challenge = URL_SAFE_NO_PAD.encode(Sha256::digest(self.verifier.as_bytes()));
        let mut u = url(
            "https://login.tidal.com/authorize",
            &[
                ("response_type", "code"),
                ("redirect_uri", &self.callback),
                ("client_id", &self.client),
                ("code_challenge", &challenge),
                ("code_challenge_method", "S256"),
                ("state", &self.state),
            ],
        )?;
        if self.callback == REDIRECT {
            u.query_pairs_mut().extend_pairs([
                ("lang", "EN"),
                ("appMode", "android"),
                ("client_unique_key", self.unique.as_str()),
                ("restrict_signup", "true"),
            ]);
        } else {
            u.query_pairs_mut().append_pair("scope", self.scopes());
        }
        let mut response = json!({"url":u.as_str()});
        if self.callback == DEFAULT_URI {
            response["local_state"] = json!(self.state);
        }
        Ok(response)
    }

    fn exchange(&mut self, redirect: Option<&str>) -> Result<()> {
        let mut form = Url::parse(TOKEN).map_err(|_| INVALID)?;
        form.query_pairs_mut()
            .append_pair("client_id", &self.client);
        if let Some(input) = redirect {
            let bad = "Paste the full final URL containing code=.";
            let u = Url::parse(input).map_err(|_| bad)?;
            let mut base = u.clone();
            base.set_query(None);
            if base != Url::parse(&self.callback).map_err(|_| bad)? || self.verifier.is_empty() {
                return Err("Final URL does not match the registered redirect URI.");
            }
            let mut states = u.query_pairs().filter(|(k, _)| k == "state");
            if states.next().is_none_or(|(_, value)| value != self.state) || states.next().is_some()
            {
                return Err("Use the complete URL from this sign-in attempt.");
            }
            if u.query_pairs().any(|(k, _)| k == "error") {
                return Err("Authorization declined. Check client ID and redirect URI.");
            }
            let mut codes = u.query_pairs().filter(|(k, _)| k == "code");
            let (_, code) = codes.next().ok_or(bad)?;
            if code.is_empty() || codes.next().is_some() {
                return Err(bad);
            }
            form.query_pairs_mut().extend_pairs([
                ("grant_type", "authorization_code"),
                ("code", &*code),
                ("redirect_uri", &self.callback),
                ("code_verifier", &self.verifier),
            ]);
            if self.callback == REDIRECT {
                form.query_pairs_mut().extend_pairs([
                    ("scope", "r_usr w_usr w_sub"),
                    ("client_unique_key", self.unique.as_str()),
                ]);
            }
        } else {
            if self.refresh.is_empty() {
                return Err(LOGIN);
            }
            form.query_pairs_mut().extend_pairs([
                ("grant_type", "refresh_token"),
                ("refresh_token", self.refresh.as_str()),
            ]);
        }
        if self.callback != REDIRECT {
            form.query_pairs_mut().append_pair("scope", self.scopes());
        }
        if !self.secret.is_empty() && (redirect.is_none() || self.callback != REDIRECT) {
            form.query_pairs_mut()
                .append_pair("client_secret", &self.secret);
        }
        let data = request(TOKEN, "", form.query().ok_or(INVALID)?)?;
        let access = field(&data, "access_token")?;
        if self.callback == REDIRECT {
            let info = request("https://api.tidal.com/v1/sessions", access, "")?;
            self.user = info["userId"].as_u64().ok_or(INVALID)?;
            self.country = field(&info, "countryCode")?.into();
        } else {
            let info = request("https://openapi.tidal.com/v2/users/me", access, "")?;
            field(&info["data"], "id")?;
            self.country = field(&info["data"]["attributes"], "country")?.into();
        }
        self.access = access.into();
        if let Ok(token) = field(&data, "refresh_token") {
            self.refresh = token.into()
        }
        self.expiry = Some(
            Instant::now()
                + Duration::from_secs(
                    data["expires_in"]
                        .as_u64()
                        .unwrap_or(14400)
                        .clamp(60, 86400)
                        - 60,
                ),
        );
        self.verifier.clear();
        self.state.clear();
        Ok(())
    }

    fn get(&mut self, path: &str, params: &[(&str, &str)]) -> Result<Value> {
        if self.expiry.is_none_or(|e| Instant::now() >= e) {
            self.exchange(None)?;
        }
        let mut u = url(&format!("https://api.tidal.com/v1/{path}"), params)?;
        u.query_pairs_mut()
            .append_pair("countryCode", &self.country);
        request(u.as_str(), &self.access, "")
    }

    fn collection(&mut self, op: &str, arg: &str) -> Result<Value> {
        let path = match op {
            "liked" => "userCollectionTracks/me".into(),
            "playlists" => "userCollectionPlaylists/me".into(),
            "playlist"
                if !arg.is_empty()
                    && arg.chars().all(|c| c.is_ascii_alphanumeric() || c == '-') =>
            {
                format!("playlists/{arg}")
            }
            "stream" | "preview" => {
                return Err("Developer sign-in supports browsing only. Open a local file to play.");
            }
            "search" => return Err("Search is unavailable with collection-only access."),
            _ => return Err(INVALID),
        };
        if self.expiry.is_none_or(|e| Instant::now() >= e) {
            self.exchange(None)?;
        }
        let u = url(
            &format!("https://openapi.tidal.com/v2/{path}/relationships/items"),
            &[("include", "items"), ("countryCode", &self.country)],
        )?;
        let data = request(u.as_str(), &self.access, "")?;
        let mut rows = Vec::new();
        for item in data["data"].as_array().ok_or(INVALID)? {
            let Some(resource) = data["included"].as_array().and_then(|items| {
                items
                    .iter()
                    .find(|v| v["id"] == item["id"] && v["type"] == item["type"])
            }) else {
                continue;
            };
            let (kind, label) = match resource["type"].as_str() {
                Some("tracks") => ("preview", "title"),
                Some("playlists") => ("playlist", "name"),
                _ => continue,
            };
            let Some(title) = resource["attributes"][label].as_str() else {
                continue;
            };
            rows.push(json!({"kind":kind,"key":field(resource,"id")?,"title":title}));
        }
        Ok(json!({"rows":rows, "developer":true}))
    }

    fn dispatch(&mut self, op: &str, arg: &str) -> Result<Value> {
        match op {
            "finish" => {
                self.exchange(Some(arg))?;
                return Ok(json!({"signed":true,"profile":self.profile_only}));
            }
            "logout" => {
                *self = Self::default();
                return Ok(json!({"signed":false}));
            }
            _ => {}
        }
        if self.access.is_empty() {
            return Err(LOGIN);
        }
        if self.profile_only {
            return Err("Profile only. Sign out and allow collection access to browse.");
        }
        if self.callback != REDIRECT {
            return self.collection(op, arg);
        }
        let id = || arg.parse::<u64>().map_err(|_| INVALID);
        let data = match op {
            "search" => self.get(
                "search",
                &[
                    ("query", arg),
                    ("types", "TRACKS,ALBUMS,ARTISTS"),
                    ("limit", "50"),
                ],
            )?,
            "liked" => self.get(
                &format!("users/{}/favorites/tracks", self.user),
                &[
                    ("order", "DATE"),
                    ("orderDirection", "DESC"),
                    ("limit", "100"),
                ],
            )?,
            "playlists" => self.get(
                &format!("users/{}/playlistsAndFavoritePlaylists", self.user),
                &[("limit", "50")],
            )?,
            "album" => self.get(&format!("albums/{}/tracks", id()?), &[("limit", "100")])?,
            "artist" => self.get(&format!("artists/{}/toptracks", id()?), &[("limit", "100")])?,
            "playlist"
                if !arg.is_empty() && arg.chars().all(|c| c.is_ascii_hexdigit() || c == '-') =>
            {
                self.get(&format!("playlists/{arg}/tracks"), &[("limit", "100")])?
            }
            "stream" => {
                let data = self.get(
                    &format!("tracks/{}/playbackinfopostpaywall", id()?),
                    &[
                        ("playbackmode", "STREAM"),
                        ("audioquality", "LOSSLESS"),
                        ("assetpresentation", "FULL"),
                    ],
                )?;
                return stream(&data);
            }
            _ => return Err(INVALID),
        };
        rows(op, &data)
    }
}

pub fn call(op: &str, arg: &str, callback: &str, secret: &str) -> Result<Value> {
    SESSION.with(|s| {
        let mut session = s.borrow_mut();
        if matches!(op, "begin" | "begin_profile") {
            if !session.access.is_empty() {
                return Err("Sign out before connecting a different app.");
            }
            session.profile_only = op == "begin_profile";
            if session.profile_only && callback.trim() == REDIRECT {
                return Err("Profile only requires a developer redirect URI.");
            }
            return session.begin(arg.trim(), callback.trim());
        }
        if op == "finish" {
            session.secret = secret.trim().into();
        }
        let result = session.dispatch(op, arg.trim());
        if op == "finish" && result.is_err() {
            session.secret.clear();
        }
        result
    })
}

fn rows(op: &str, data: &Value) -> Result<Value> {
    let mut items = Vec::new();
    let mut add = |kind: &str, group: &Value| -> Result<()> {
        for raw in group["items"].as_array().ok_or(INVALID)? {
            let t = raw
                .get("item")
                .or_else(|| raw.get("playlist"))
                .unwrap_or(raw);
            if t.is_null() || t["allowStreaming"] == false {
                continue;
            }
            let id = if kind == "playlist" {
                field(t, "uuid")?.to_string()
            } else {
                t["id"].as_u64().ok_or(INVALID)?.to_string()
            };
            let title = field(t, if kind == "artist" { "name" } else { "title" })?;
            let artist = t["artist"]["name"]
                .as_str()
                .or_else(|| t["artists"][0]["name"].as_str())
                .unwrap_or("");
            items.push(json!({"kind":kind,"key":id,"title":title,"artist":artist,
                "album":t["album"]["title"].as_str().unwrap_or(""),"duration":t["duration"].as_u64().unwrap_or(0)}));
        }
        Ok(())
    };
    if op == "search" {
        for (kind, k) in [
            ("track", "tracks"),
            ("album", "albums"),
            ("artist", "artists"),
        ] {
            if data[k].is_object() {
                add(kind, &data[k])?;
            }
        }
    } else {
        add(
            if op == "playlists" {
                "playlist"
            } else {
                "track"
            },
            data,
        )?;
    }
    Ok(json!({"rows":items}))
}

fn attr<'a>(s: &'a str, key: &str) -> Option<&'a str> {
    s.split_once(&format!(" {key}=\""))?
        .1
        .split_once('"')
        .map(|p| p.0)
}
fn stream(data: &Value) -> Result<Value> {
    let decoded = manifest::decode(field(data, "manifestMimeType")?, field(data, "manifest")?)
        .map_err(|e| match e {
            TidalError::Drm(_) => DRM,
            _ => "Unsupported stream format.",
        })?;
    match decoded.source {
        StreamSource::Direct(link) => Ok(json!({"direct":link})),
        StreamSource::Dash(xml) => {
            let tag = xml
                .split_once("<SegmentTemplate")
                .and_then(|(_, s)| s.split_once('>'))
                .ok_or(INVALID)?
                .0;
            let pattern = attr(tag, "media").ok_or(INVALID)?.replace("&amp;", "&");
            if !pattern.starts_with("https://")
                || !decoded
                    .init_url
                    .as_ref()
                    .is_some_and(|s| s.starts_with("https://"))
                || !pattern.contains("$Number$")
            {
                return Err("Unsupported segment format.");
            }
            let first = attr(tag, "startNumber")
                .unwrap_or("1")
                .parse::<u32>()
                .map_err(|_| INVALID)?;
            let scale = attr(tag, "timescale")
                .unwrap_or("1")
                .parse::<u32>()
                .map_err(|_| INVALID)?;
            if scale == 0 {
                return Err(INVALID);
            }
            let mut starts = vec![];
            let mut at = 0u64;
            for s in xml.split("<S ").skip(1) {
                let tag = &s[..s.find('>').ok_or(INVALID)?];
                let tag = format!(" {tag}");
                let d = attr(&tag, "d")
                    .ok_or(INVALID)?
                    .parse::<u32>()
                    .map_err(|_| INVALID)?;
                let r = attr(&tag, "r")
                    .unwrap_or("0")
                    .parse::<u16>()
                    .map_err(|_| INVALID)?;
                if d == 0 || starts.len() + r as usize >= 10000 {
                    return Err(INVALID);
                }
                for _ in 0..=r {
                    starts.push(at as f64 / scale as f64);
                    at += u64::from(d);
                }
            }
            if starts.is_empty() {
                return Err(INVALID);
            }
            Ok(
                json!({"init":decoded.init_url.ok_or(INVALID)?,"pattern":pattern,"first":first,"starts":starts}),
            )
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use base64::engine::general_purpose::STANDARD;

    fn mpd(body: &str) -> Value {
        json!({"manifestMimeType":"application/dash+xml","manifest":STANDARD.encode(body)})
    }

    #[test]
    fn challenge_and_session() {
        let mut session = Session::default();
        assert_eq!(session.dispatch("liked", "").unwrap_err(), LOGIN);
        let auth = session.begin("fixture", REDIRECT).unwrap();
        let url = Url::parse(auth["url"].as_str().unwrap()).unwrap();
        assert_eq!(url.host_str(), Some("login.tidal.com"));
        let params: std::collections::HashMap<_, _> = url.query_pairs().collect();
        assert_eq!(params["code_challenge_method"], "S256");
        assert_eq!(
            params["code_challenge"],
            URL_SAFE_NO_PAD.encode(Sha256::digest(session.verifier.as_bytes()))
        );
        assert!(
            session
                .exchange(Some(
                    "https://tidal.com.invalid/android/login/auth?code=fake"
                ))
                .is_err()
        );
        assert!(
            session
                .exchange(Some("https://tidal.com/android/login/auth"))
                .is_err()
        );
        let signed = session
            .dispatch(
                "finish",
                &format!("{REDIRECT}?code=test-code&state={}", session.state),
            )
            .unwrap();
        assert_eq!(signed["signed"], true);
        assert_eq!(
            session.dispatch("liked", "").unwrap()["rows"][0]["key"],
            "732"
        );
        session.expiry = Some(Instant::now());
        assert_eq!(
            session.dispatch("album", "10").unwrap()["rows"][0]["title"],
            "Glass"
        );
        session.dispatch("logout", "").unwrap();
        assert!(session.refresh.is_empty());
        assert_eq!(session.dispatch("search", "test").unwrap_err(), LOGIN);
    }

    #[test]
    fn registered_callback_and_refresh_secret() {
        let base = "http://localhost:4123/callback/";
        let auth = call("begin", " fixture ", base, "").unwrap();
        let u = Url::parse(auth["url"].as_str().unwrap()).unwrap();
        let params: std::collections::HashMap<_, _> = u.query_pairs().collect();
        assert_eq!(params["redirect_uri"], base);
        assert_eq!(params["scope"], "user.read collection.read");
        assert!(!params.contains_key("appMode") && !params.contains_key("client_secret"));
        let state = &params["state"];
        let final_url = format!("{base}?code=test-code&state={state}");
        for wrong in [
            final_url.replace("4123", "4124"),
            final_url.replace("/?", "?"),
            final_url.replace("localhost", "localhost.example"),
            final_url.replace(state.as_ref(), "other"),
            format!("{final_url}&state={state}"),
            format!("{final_url}&code=duplicate"),
        ] {
            assert!(call("finish", &wrong, "", "test-only").is_err());
        }
        call("finish", &final_url, "", "test-only").unwrap();
        assert_eq!(
            call("liked", "", "", "").unwrap()["rows"][0]["title"],
            "Glass"
        );
        assert_eq!(
            call("playlists", "", "", "").unwrap()["rows"][0]["key"],
            "abc-123"
        );
        assert!(call("stream", "123", "", "").is_err());
        SESSION.with(|s| {
            let mut session = s.borrow_mut();
            assert_eq!(session.secret, "test-only");
            session.exchange(None).unwrap();
        });
        call("logout", "", "", "").unwrap();
        SESSION.with(|s| assert!(s.borrow().secret.is_empty()));
    }

    #[test]
    fn profile_login_skips_collections() {
        let auth = call("begin_profile", "fixture", DEFAULT_URI, "").unwrap();
        let u = Url::parse(auth["url"].as_str().unwrap()).unwrap();
        let params: std::collections::HashMap<_, _> = u.query_pairs().collect();
        assert_eq!(params["scope"], "user.read");
        let final_url = format!("{DEFAULT_URI}?code=test-code&state={}", params["state"]);
        let signed = call("finish", &final_url, "", "").unwrap();
        assert_eq!(signed["profile"], true);
        assert!(
            call("liked", "", "", "")
                .unwrap_err()
                .starts_with("Profile only")
        );
        call("logout", "", "", "").unwrap();
    }

    #[test]
    fn invalid_callback_or_client() {
        let mut session = Session::default();
        for bad in [
            "http://example.org/path",
            "https://user@example.org/path",
            "https://example.org/?code=old",
            "https://example.org/#old",
            "broken",
        ] {
            assert!(session.begin("fixture", bad).is_err());
        }
        for bad in ["", "   ", "user@example.org", "two ids"] {
            assert!(session.begin(bad, "").is_err());
        }
    }

    #[test]
    fn search_and_playlists() {
        let result=rows("search",&json!({"tracks":{"items":[{"id":1,"title":"A","artist":{"name":"Artist"},"album":{"title":"Album"}}]},"albums":{"items":[{"id":2,"title":"Album"}]},"artists":{"items":[{"id":3,"name":"Artist"}]}})).unwrap();
        assert_eq!(result["rows"][0]["album"], "Album");
        assert_eq!(result["rows"][1]["kind"], "album");
        assert_eq!(result["rows"][2]["title"], "Artist");
        let playlists = rows(
            "playlists",
            &json!({"items":[{"playlist":{"uuid":"abc-123","title":"List"}}]}),
        )
        .unwrap();
        assert_eq!(playlists["rows"][0]["key"], "abc-123");
    }

    #[test]
    fn dash_timeline_is_bounded_and_drm_is_refused() {
        let xml = r#"<MPD><SegmentTemplate initialization="https://cdn/0" media="https://cdn/$Number$?a=b&amp;c=d" timescale="1000" startNumber="4"><SegmentTimeline><S t="0" d="2500" r="2"/><S d="500"/></SegmentTimeline></SegmentTemplate></MPD>"#;
        let plan = stream(&mpd(xml)).unwrap();
        assert_eq!(plan["starts"], json!([0.0, 2.5, 5.0, 7.5]));
        assert_eq!(plan["first"], 4);
        assert_eq!(plan["pattern"], "https://cdn/$Number$?a=b&c=d");
        assert!(stream(&mpd(&xml.replace("r=\"2\"", "r=\"65535\""))).is_err());
        assert!(stream(&mpd(&xml.replace("https:", "file:"))).is_err());
        assert_eq!(
            stream(&mpd(&xml.replace("<MPD>", "<MPD><ContentProtection/>"))).unwrap_err(),
            DRM
        );
    }
}
