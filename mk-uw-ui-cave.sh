#!/usr/bin/env bash
# Assembles uw_ui_cave.S and prints uw_ui_cave.h: ./mk-uw-ui-cave.sh > uw_ui_cave.h
# build-uw-patcher.sh checks that the two still match.
set -euo pipefail
cd "$(dirname "$0")"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
as uw_ui_cave.S -o "$work/c.o"
ld -Ttext=0x843c00 -e start "$work/c.o" -o "$work/c.elf"
objcopy -O binary -j .text "$work/c.elf" "$work/c.bin"
objdump -d -M intel "$work/c.elf" > "$work/c.txt"
if grep '\[rip' "$work/c.txt" >&2; then echo 'uw_ui_cave.S: reads execute-only memory' >&2; exit 1; fi
at() { printf '0x%xul' "0x$(nm "$work/c.elf" | awk -v n="$1" '$3 == n { print $1 }')"; }
echo '/* Generated from uw_ui_cave.S by mk-uw-ui-cave.sh. */'
echo "#define UWI_CAVE       $(at start)"
echo "#define UWI_CAVE_CLIP  $(at clip)"
echo "#define UWI_CAVE_DRAW  $(at draw)"
echo 'static const uint8_t uwi_cave[] = {'
od -An -v -tx1 -w16 "$work/c.bin" | sed 's/ \(..\)/ 0x\1,/g; s/^/   /'
echo '};'
