//! Native air/OS entry points. Only compile the platform-independent parts of Seaglass.
mod airos_callback;
pub mod player {
    pub mod queue;
    // Context types needed by the shared queue, without the SQLite and import modules.
    pub mod source {
        use crate::tidal::models::RadioSeed;
        use serde::{Deserialize, Serialize};
        #[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
        pub enum PlaySource {
            Album {
                id: u64,
                title: String,
            },
            Playlist {
                uuid: String,
                title: String,
            },
            Mix {
                id: String,
                title: String,
            },
            Radio {
                seed: RadioSeed,
                id: u64,
                title: String,
            },
            LikedTracks,
        }
        impl PlaySource {
            pub fn sanitize(self, valid: impl Fn(&str) -> bool) -> Option<Self> {
                if matches!(&self, Self::Playlist{uuid,..} if !valid(uuid)) {
                    None
                } else {
                    Some(self)
                }
            }
        }
    }
    pub use source::PlaySource;
}
pub mod tidal {
    pub mod air;
    pub mod manifest;
    pub mod models {
        use serde::{Deserialize, Serialize};
        #[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, Serialize, Deserialize)]
        pub struct TrackId(pub u64);
        #[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
        pub enum RadioSeed {
            Track,
            Artist,
        }
        #[derive(Debug)]
        pub enum StreamSource {
            Dash(String),
            Direct(String),
        }
    }
    pub type Result<T> = std::result::Result<T, TidalError>;
    #[derive(Debug)]
    pub enum TidalError {
        Decode(String),
        Drm(String),
        UnsupportedStream(String),
    }
}

use player::queue::{Queue, Repeat};
use std::ffi::{CStr, CString, c_char};
use tidal::models::TrackId;

// The window looper has its own queue. Network requests run on one service
// looper, never calling back into the queue or holding its address.
#[unsafe(no_mangle)]
extern "C" fn sg_new_queue() -> *mut Queue {
    Box::into_raw(Box::default())
}

#[unsafe(no_mangle)]
unsafe extern "C" fn sg_drop_queue(q: *mut Queue) {
    drop(unsafe { Box::from_raw(q) })
}

#[unsafe(no_mangle)]
unsafe extern "C" fn sg_queue(
    q: &mut Queue,
    op: i32,
    ids: *const u64,
    count: usize,
    index: usize,
) -> u64 {
    let id = match op {
        1 if count > 0 && !ids.is_null() => {
            let ids = unsafe { std::slice::from_raw_parts(ids, count) };
            q.set_context(
                ids.iter().copied().map(TrackId).collect(),
                index,
                None,
                &mut rand::rng(),
            )
        }
        2 => q.previous().or_else(|| q.current()),
        3 => q.advance(),
        4 if q.repeat() != Repeat::One => q.advance(),
        5 => {
            q.set_shuffle(index != 0, &mut rand::rng());
            q.current()
        }
        6 => {
            q.set_repeat(match index {
                1 => Repeat::All,
                2 => Repeat::One,
                _ => Repeat::Off,
            });
            q.current()
        }
        7 => q.peek_next(),
        8 => {
            *q = Queue::default();
            None
        }
        9 if !ids.is_null() => {
            q.enqueue(&[TrackId(unsafe { *ids })], false);
            q.current()
        }
        _ => q.current(),
    };
    id.map_or(0, |t| t.0)
}

#[unsafe(no_mangle)]
unsafe extern "C" fn sg_protected(bytes: *const u8, n: usize) -> bool {
    n == 0
        || tidal::manifest::find_init_drm_box(unsafe { std::slice::from_raw_parts(bytes, n) })
            .is_some()
}

#[unsafe(no_mangle)]
unsafe extern "C" fn sg_call(
    op: *const c_char,
    arg: *const c_char,
    callback: *const c_char,
    secret: *const c_char,
) -> *mut c_char {
    let op = unsafe { CStr::from_ptr(op) }.to_string_lossy();
    let arg = unsafe { CStr::from_ptr(arg) }.to_string_lossy();
    let callback = unsafe { CStr::from_ptr(callback) }.to_string_lossy();
    let secret = unsafe { CStr::from_ptr(secret) }.to_string_lossy();
    let value = tidal::air::call(&op, &arg, &callback, &secret)
        .unwrap_or_else(|e| serde_json::json!({"error":e}));
    CString::new(value.to_string())
        .unwrap_or_default()
        .into_raw()
}
#[unsafe(no_mangle)]
unsafe extern "C" fn sg_free(s: *mut c_char) {
    drop(unsafe { CString::from_raw(s) })
}
