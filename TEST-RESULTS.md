# Verification report — 0.4.0

## Environment and scope

The preparation environment had `cc`, Xvfb, Node.js and the installed shared
libraries libwayland-client/server, libxkbcommon and FreeType. Cargo, rustc,
Wayland/xkbcommon/FreeType development headers and a real Wayland desktop were
not available. Network installation was unavailable. The adapter tests were
compiled with temporary local C declarations for the installed library ABI,
then linked and executed against the **actual** shared libraries. Those temporary
declarations are not part of this source distribution; normal builds and the
provided shell test use the official development headers via pkg-config.

The full Rust project has not been compiled or run in this environment. No claim
is made of a verified full Rust build, real KWin behavior, or live TrueConf chat
functionality in this version. X11 fallback tested without optional Xft.

## Executed tests

| Test | Result |
|---|---|
| C Wayland/raster with `-Wall -Wextra -Werror` | Passed against local ABI declarations |
| SHM configure / attach / release and delayed redraw | Passed (actual Wayland protocol on mock server) |
| 2-buffer cap and no writing busy buffer | Passed |
| Rounded alpha/region, transparent gaps, clearing previous pixels | Passed |
| No attach on unchanged pixels when alternate slot is available | Passed |
| Russian FreeType glyph rasterization and width | Passed |
| xkbcommon Cyrillic key input | Passed |
| Ctrl+V asynchronous clipboard through compositor data offer | Passed |
| Focus mode 0/2, no exclusive keyboard mode | Passed |
| Drag commits position once on release | Passed |
| Wake-fd priority, idle wait | Passed |
| Optional presentation-time request and feedback | Passed on mock server |
| Missing layer-shell fails cleanly / compositor close returns failure | Passed |
| AddressSanitizer + UndefinedBehaviorSanitizer + LeakSanitizer | Main client test exited 0, no diagnostic reports |
| X11 fallback: expanded/collapsed input shape, cached repaint, IPC wake | Passed in Xvfb |
| JavaScript syntax of unchanged extension | Passed |
| Persistent OFF mock regressions (worker restart, stale retry, fast clicks) | Passed |
| Full Rust compilation and Rust unit tests | Not run (toolchain unavailable) |
| Actual KWin desktop/fullscreen interactions, live chat, CPU/GPU timings | Not run |

## Adapter-only memory observation

One final ordinary mock-client run (not sanitized):

```
Rss:                 2896 kB
Pss:                 1914 kB
Private_Clean:        624 kB
Private_Dirty:       1032 kB
```

These are the **C test executable only**, including the test fixture, XKB, direct
FreeType and sparse SHM. It did not load Rust or a real chat history. PSS/USS are
not predictions of the final application's memory. ASan test memory is much
larger and is not included in the comparison. The adapter's `ldd` showed
libwayland-client, libxkbcommon and libfreetype with their local transitive
libraries; no X11, Xft or Fontconfig. Arch's library builds can differ.

In the final test, one expanded update damaged only 250×57 pixels instead of the
whole 390×480 surface; collapsing cleared that same 250×57 rectangle. An identical
next frame had damage 0×0 and submitted=0. These are fixture geometries, not a
performance benchmark for a complete chat. The mock presentation timestamps are
simulated by a local server; only real KWin feedback can establish display latency.

## Extension compatibility

`extension.crx` is byte-for-byte unchanged from 0.3.4:

```
SHA256 7e2fed7f946937d65cb0e2f0f2030414b81a55c3bcbe367b4984b872b9557af6
```

The extension source files and `extension-id.txt` were also preserved. No new
extension permissions, token exchange, remote server or browser-policy changes.
