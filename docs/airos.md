# Seaglass for air/OS

This is the first native x86_64 port of Seaglass 0.6.0. Unofficial client, not affiliated with TIDAL.

## Listen

Install the Seaglass HPKG through airStore and open Seaglass from Applications.
Choose **Open files…** to play your own audio without an account. Select several
files to make a queue. Double-click a desktop row or tap a touch row to play.
Use **Playback** for shuffle, repeat and adding a track to the queue. On mobile
the shuffle and repeat controls sit beside the scrubber. Previous restarts the
current track after three seconds. MobileShell can start or stop during playback.

## Streaming preview

Sign-in requires a subscription and an authorized client ID compatible with
the upstream PKCE flow. This build includes no client ID or secret. Enter the
ID in the sign-in window or set TIDAL_CLIENT_ID at launch. This is an app
identifier. Never enter your email or password in this field. **Open browser**
becomes available when the ID is filled in. If the browser does not open,
choose **Copy link** and paste the link into your browser. Then
authenticate in your browser, copy the final redirect address into the masked
field, then select **Sign in**. Keep the redirect private. If your client
requires a secret for refresh, supply TIDAL_CLIENT_SECRET at launch.
Session credentials live in memory until sign-out or exit.

Use **Library** on the desktop or **Actions** on touch to open liked tracks
or playlists. Enter a query and press Return to find tracks, albums or artists.
Results use the first page of each collection, up to 50 per search category
or playlist list and 100 tracks per collection. This preview requests lossless
stereo. It handles clear numbered DASH segments and direct streams. DRM-protected
streams are refused. Audio streams stay in memory.

Online access uses the private API described in the upstream README and can
stop working if the provider changes access. Live account playback has not
been verified for this release. This port uses the system mixer. Exclusive
output, Jam, remote control, library editing, saved sessions, queue restoration,
lyrics, themes and scrobbling are outside this release.

## Build on Linux

Use the air/OS x86_64 cross SDK and dependency tree for Haiku
069277857254109392fb274f2da8ced73828e50b, with Mobile Kit 7, system libcurl 4
and FFmpeg 6 development files. AIROS_SDK and AIROS_DEPS default to
/data1/airos/sdk and /data1/airos/deps. Each should contain the x86_64 directory.

    rustup toolchain install nightly-2026-12-27 --profile minimal --component rust-src,clippy,rustfmt
    cd airos
    export RUSTUP_TOOLCHAIN=nightly-2026-12-27
    cargo test --locked --lib -- --skip export_bindings
    cargo clippy --locked --all-targets -- -D warnings
    ./build.sh

The HPKG and executable appear in airos/build. The two skipped tests export
TypeScript bindings for Tauri. The Be frontend links the upstream Rust queue
and manifest checks through src-tauri/src/airos.rs. The service looper owns the
Rust session. Network requests use system libcurl, and FFmpeg decodes into a
bounded stereo buffer consumed by BSoundPlayer. The application icon is an
original HVIF. Regenerate it with the command recorded in airos/Icon.rdef.

Source and license are available at https://github.com/airos-works/Seaglass/tree/airos
under GPL-3.0. Based on BeBanana1/Seaglass commit 5d82bd68.
