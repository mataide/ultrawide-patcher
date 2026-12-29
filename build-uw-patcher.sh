#!/usr/bin/env bash
# Builds builds/uw-patcher_<version>.elf and builds/uw-unpatcher_<version>.elf from uw-patcher.c, after testing
# the service, the five-site logic, the label and the interface on the PC. SDK is a ps5-payload-sdk.
# <version> is VERSION in uw-patcher.c: Payload Manager shows the version it finds in the file name.
# Also writes payloads.json, the Payload Manager catalog entry for these two files. It stays beside
# this script: the address people add in Payload Manager points there. icons.json, made from icons/*.svg,
# is beside it for the same reason.
set -euo pipefail
cd "$(dirname "$0")"
SDK=${SDK:-$HOME/pc5-ultrawide/src/.build/PS5_Vulkan/.deps/native/ps5-payload-sdk}
version=$(sed -nE 's/^#define[[:space:]]+VERSION[[:space:]]+"([^"]*)".*/\1/p' uw-patcher.c)
[[ $version =~ ^v[0-9]+(\.[0-9]+)+$ ]] || { echo "uw-patcher.c: VERSION is '$version', expected something like v3.4" >&2; exit 1; }
patcher=uw-patcher_$version.elf
unpatcher=uw-unpatcher_$version.elf
out=builds
mkdir -p "$out"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
flags=(-Wall -Wextra -Werror -O1 -g -pthread)
# v3.10: kernel-memory calls go through the lock in uw_kmem.h (see there).
wraps=()
for f in mdbg_copyout mdbg_copyin kernel_copyout kernel_copyin kernel_get_proc kernel_proc_copyin kernel_proc_copyout kernel_get_vmem_protection kernel_mprotect kernel_dynlib_dlsym; do
    wraps+=(-Wl,--wrap=$f)
done
./mk-uw-ui-cave.sh | cmp - uw_ui_cave.h || { echo "uw_ui_cave.h is not from uw_ui_cave.S: run ./mk-uw-ui-cave.sh > uw_ui_cave.h" >&2; exit 1; }
for check in address,undefined thread; do
    cc -std=gnu11 "${flags[@]}" -fsanitize=$check -fno-sanitize-recover=all "${wraps[@]}" test-uw-daemon.c -o "$work/test"
    setarch -R "$work/test"
    cc -std=gnu11 "${flags[@]}" -Ihost-stubs -fsanitize=$check -fno-sanitize-recover=all "${wraps[@]}" test-uw-label.c -o "$work/label"
    setarch -R "$work/label"
    cc -std=gnu11 "${flags[@]}" -Ihost-stubs -fsanitize=$check -fno-sanitize-recover=all "${wraps[@]}" test-uw-ui.c -o "$work/ui"
    setarch -R "$work/ui"
    for tool in "" -DUNPATCH; do
        cc -std=gnu11 "${flags[@]}" $tool -Ihost-stubs -fsanitize=$check -fno-sanitize-recover=all "${wraps[@]}" test-uw-sites.c -o "$work/sites"
        setarch -R "$work/sites"
    done
done
printf '#include "uw_hdmi_client.h"\nint main(void) { return uw_hdmi_restore(); }\n' > "$work/a.c"
cp "$work/a.c" "$work/a.cpp"
cc -std=c99 -D_DEFAULT_SOURCE -Wall -Wextra -Wpedantic -Werror -I. "$work/a.c" -o "$work/a"
c++ -std=c++11 -Wall -Wextra -Wpedantic -Werror -I. "$work/a.cpp" -o "$work/a"
echo "uw_hdmi_client.h: C99 and C++11, no warnings"
"$SDK/bin/prospero-clang" -Wall -Wextra -Werror -O2 "${wraps[@]}" uw-patcher.c -o "$out/$patcher" -lkernel_sys
"$SDK/bin/prospero-clang" -Wall -Wextra -Werror -O2 "${wraps[@]}" -DUNPATCH uw-patcher.c -o "$out/$unpatcher" -lkernel_sys
sha256sum "$out/$patcher" "$out/$unpatcher" uw_hdmi_client.h

repo=https://github.com/mataide/ultrawide-patcher
sha() { sha256sum "$1" | cut -d' ' -f1; }
cat > payloads.json <<EOF
{
  "name": "Ultrawide Patcher",
  "icons_url": "icons.json",
  "payloads": [
    {
      "id": "uw-patcher",
      "name": "UW Patcher",
      "filename": "$patcher",
      "url": "$repo/releases/download/$version/$patcher",
      "description": "Native ultrawide HDMI output (21:9 and 32:9), with an undistorted PS5 interface in 21:9. Firmware 13.xx, tested on 13.40 only. Stays running until the console restarts.",
      "version": "$version",
      "category": "Utilities & Tools",
      "checksum": "$(sha "$out/$patcher")",
      "icon_key": "uw-patcher",
      "source": "$repo"
    },
    {
      "id": "uw-unpatcher",
      "name": "UW Unpatcher",
      "filename": "$unpatcher",
      "url": "$repo/releases/download/$version/$unpatcher",
      "description": "Stops UW Patcher and undoes its changes without restarting the console. Firmware 13.xx, tested on 13.40 only.",
      "version": "$version",
      "category": "Utilities & Tools",
      "checksum": "$(sha "$out/$unpatcher")",
      "icon_key": "uw-unpatcher",
      "source": "$repo"
    }
  ]
}
EOF
icon() { printf 'data:image/svg+xml;base64,%s' "$(base64 -w0 "icons/$1.svg")"; }
cat > icons.json <<EOF
{
  "icons": {
    "uw-patcher": "$(icon uw-patcher)",
    "uw-unpatcher": "$(icon uw-unpatcher)"
  }
}
EOF
echo "payloads.json, icons.json: $version, for the GitHub release $version"
