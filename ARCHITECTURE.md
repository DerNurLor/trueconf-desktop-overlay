# Архитектура 0.4.0

## Разделение ответственности

```
Existing TrueConf extension (unchanged CRX + ID)
       | Native Messaging: bounded frames, stdin/stdout
       v
Rust: native.rs (reader + writer, bounded command/ack queues)
       | Arc<Snapshot> + UnixStream wake
       v
Rust: main.rs (UI state, layout, message actions, 9s timer)
       | FFI (one graphical thread)
       v
C: wayland.c (layer-shell v4 + wl_shm + input region + seat)
       | raster.c (FreeType direct file, glyph LRU, premultiplied ARGB)
       v
Wayland compositor (KWin)
```

`cargo build` selects exactly one GUI implementation. Wayland is default; X11 is
an alternate feature. This avoids pulling X11/Xft/Fontconfig into the Wayland
binary even if their packages are installed. No crates are fetched from Cargo.

## Surface lifecycle

- Discover the registry with an asynchronous sync request and 4s startup timeout.
- Require layer-shell v4+, bind v4, choose overlay layer, bottom/right anchor,
  fixed 390×480 logical size, exclusive zone -1. No space is reserved from other apps.
- Start with an empty input region and commit without any buffer. Wait at most
  4s for configure; acknowledge before initial buffer attachment.
- The window's logical size never changes on hover. Only pixels and the input
  region change. No window-manager animation is explicitly requested.
- Use ordinary keyboard on-demand mode (2) when expanded, none (0) when collapsed.
  Never use exclusive mode. Rust accepts key/paste events only while the composer
  has input intent. Keyboard leave clears focus/repeat/paste.
- On layer close or connection failure, return a failure to the Rust main loop,
  close resources and terminate; the existing extension manages reconnection.

## Buffer ownership

A slot is writable only while `busy == 0`. First slot allocated during init;
second allocated only when no available slot exists. Each memfd is size-sealed,
shared with the compositor through `wl_shm_pool` and mapped with `MAP_SHARED`.
`wl_buffer.release` is the only signal that marks a submitted slot writable.

If both slots are busy, Rust skips rendering, clears stale hit targets and waits.
The release callback queues a redraw event; the next frame uses the newest UI
state. There is no third buffer and no wait on the compositor from the draw code.

Every canvas tracks the bounding area and occupied span on each row. Clearing
only those spans prevents writing transparent rows. When a different buffer
from the previous frame is available, compare only the union of occupied spans;
use memcmp to skip equal rows, then derive a bounding damage rectangle. Identical
pixels do not cause another buffer attachment. If only the last buffer is
available, conservatively damage the union of previous/current content. No
read-modify-write of an in-flight buffer (reading its pixels to compare is safe).

Rounded filled rectangles are rendered with opaque ARGB. Text blends FreeType
alpha coverage onto premultiplied pixels. Glyphs cached by Unicode code point in
192 fixed-size entries (14px font; no font discovery, no full shaping engine).
`wl_region` uses clipped rounded-rectangle spans grouped into rectangles and
changes only when geometry changes. Transparent gaps are never part of input.

## Event handling and responsiveness

- `wl_display_prepare_read` / `poll` / `read_events` / `cancel_read` lifecycle.
  When a browser wake byte is available, handle it first. Nonblocking flush with
  POLLOUT retry; startup discovery and configure have bounded waits.
- No timer-driven animation or screen polling. Wake for Wayland events, IPC,
  key repeat, pending-paste timeout, Rust dismissal/confirmation deadlines.
- Adjacent drag motions are coalesced; the position is applied once at release.
  Pointer events are delivered only to the overlay's input region. No global grab.
- Clipboard uses compositor-provided `wl_data_offer` and a nonblocking pipe,
  capped at 4096 bytes and 3 seconds. No selection scraping in the background.
- Keymap delivered by compositor is mapped read-only, capped at 4 MiB, parsed by
  xkbcommon. Keyboard repeat is capped to 50/s. Cyrillic and Latin verified.
- IPC retains two blocking threads instead of risking graphical stalls on a
  blocking browser write or read. The UI uses a single event loop. Browser
  snapshots remain bounded, Arc-shared, and compared outside the bus mutex.
- ACK queue now stores up to 64 replies instead of a single overwritable slot.
  When collapsed, changes that do not alter the visible toolbar or trigger a
  notice no longer force repaint. Draft-tail measurement probes only a small
  visible suffix. Full message geometry is still calculated when drawing the
  expanded view; glyph rasterization is cached, not a complete message layout cache.

## Diagnostics and limits

`TRUECONF_PROFILE=1` logs microsecond stage timings and optional presentation-time
feedback. The feedback object count is capped at four and no feedback is requested
in normal mode. Timings use the compositor's advertised clock for presentation.
The reported submit time is queuing, not completion; a mock server's feedback
is not actual frame presentation. GPU and KWin latency require target testing.

The 390×480×4 canvas is 748,800 bytes (731.25 KiB) per slot. With two slots the
mapped SHM size is 1,497,600 bytes; physical residency depends on touched rows
and the compositor. The glyph cache uses about 200 KiB if all slots are touched,
plus xkb keymap, Rust state, library pages and allocator overhead. No claim of
1 MiB process RSS can be made from these design bounds.

## Protocol references

- Core Wayland: https://wayland.app/protocols/wayland
- Layer shell: https://wayland.app/protocols/wlr-layer-shell-unstable-v1
- Presentation time: https://wayland.app/protocols/presentation-time

`layer_shell.h` and `presentation.h` contain small protocol-interface metadata
for the specific versions used, not a new wire-protocol implementation. The
actual serialization, FD passing, object IDs and dispatch use system libwayland.
