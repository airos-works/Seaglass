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

On the welcome screen enter the **Client ID** from an authorized PKCE client.
**Client secret (optional)** is sent only to the TIDAL token endpoint for
developer code exchange and session refresh. It stays out of the browser URL.
These are app credentials. Enter your TIDAL password only on TIDAL’s website.
You can also prefill the two fields with TIDAL_CLIENT_ID and TIDAL_CLIENT_SECRET
at launch. Seaglass includes no credentials and keeps these fields in memory
until sign-out or exit. **Sign in…** opens the same settings during local playback.

### TIDAL Developer apps

In your [developer dashboard](https://developer.tidal.com/) register
`http://127.0.0.1:53683/callback` with no trailing slash. Enable the
`user.read` and `collection.read` scopes. This is the default **Redirect URI**
on air/OS. Choose **Sign in…**, then **Open browser**. Complete sign-in in a
browser on this device. Seaglass listens only on the loopback address for
up to five minutes while this dialog is open. It validates the callback
against the current sign-in attempt. Close the dialog to cancel it.

For a minimal login test, tick **Profile only (no collection access)** in
the sign-in window. This requests only `user.read` and skips library calls.
If it succeeds and the full request fails, check the `collection.read`
permission in the developer dashboard. Sign out before changing access.
If TIDAL rejects both requests before consent, note the error number and
contact TIDAL developer support. Do not share the secret or callback link.

If needed, choose **Copy link** to open the same request in another browser.
If TIDAL shows error 11102 before login, check that the ID is active and
the redirect matches the registered address exactly, including the port,
path and trailing slash. The secret is not used at this step. Other HTTPS
and HTTP loopback callbacks without a query or fragment can be entered
manually. For manual completion paste the full returned address containing
code and state into **Final URL** and choose **Sign in**. Keep this address
private. Changing the ID or redirect URI starts a new sign-in attempt.

Developer sign-in uses the [public API](https://tidal-music.github.io/tidal-api-reference/tidal-api-oas.json).
Use **Library** on desktop or **Actions** on touch to browse the first page
of liked tracks and saved playlists. This mode is read-only. Search and
TIDAL playback are unavailable. Local audio playback remains available.

### Upstream client mode

For a compatible authorized client registered with the original
`https://tidal.com/android/login/auth` redirect, enter that URI and use
manual completion. This mode uses the upstream private API. Enter a query
and press Return to find tracks, albums or artists.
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
