#!/usr/bin/env bash
# Real libwayland wire test against a small mock server; not a KWin test.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d)
server_pid=
cleanup(){ if [[ -n "$server_pid" ]]; then kill "$server_pid" 2>/dev/null || true; wait "$server_pid" 2>/dev/null || true; fi; rm -rf "$work"; }
trap cleanup EXIT
read -ra client_cflags <<< "$(pkg-config --cflags wayland-client xkbcommon freetype2)"
read -ra client_libs <<< "$(pkg-config --libs wayland-client xkbcommon freetype2)"
read -ra server_cflags <<< "$(pkg-config --cflags wayland-server xkbcommon)"
read -ra server_libs <<< "$(pkg-config --libs wayland-server xkbcommon)"
cc=${CC:-cc}
"$cc" -std=gnu11 -O2 -Wall -Wextra "${client_cflags[@]}" tests/raster-render.c src/raster.c "${client_libs[@]}" -o "$work/raster"
"$cc" -std=gnu11 -O2 -Wall -Wextra "${server_cflags[@]}" tests/mock-wayland-server.c "${server_libs[@]}" -o "$work/server"
"$cc" -std=gnu11 -O2 -Wall -Wextra "${client_cflags[@]}" tests/wayland-client.c src/raster.c "${client_libs[@]}" -o "$work/client"
"$work/raster"
mkdir -m 700 "$work/runtime"
export XDG_RUNTIME_DIR="$work/runtime" WAYLAND_DISPLAY=tc-test TRUECONF_PROFILE=1
run_case(){
  local server_arg=$1 client_arg=$2
  "$work/server" "$server_arg" > "$work/server.log" 2>&1 & server_pid=$!
  for ((i=0;i<100;i++)); do [[ -S "$XDG_RUNTIME_DIR/tc-test" ]] && break; kill -0 "$server_pid" 2>/dev/null || break; sleep .02; done
  if [[ ! -S "$XDG_RUNTIME_DIR/tc-test" ]]; then cat "$work/server.log"; return 1; fi
  local rc=0; timeout 12 "$work/client" "$client_arg" || rc=$?
  cat "$work/server.log"
  if ! kill -0 "$server_pid" 2>/dev/null; then rc=1; fi
  kill "$server_pid" 2>/dev/null || true; wait "$server_pid" 2>/dev/null || true; server_pid=
  rm -f "$XDG_RUNTIME_DIR/tc-test" "$XDG_RUNTIME_DIR/tc-test.lock"
  return "$rc"
}
run_case '' ''
run_case '--no-layer' '--expect-no-layer'
run_case '--close-after-frame' '--expect-close'
echo 'All Wayland native adapter tests passed.'
