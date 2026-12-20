#!/bin/bash
# Assemble + link OM-1 Half-Frame Diptych mod with --emit-relocs for [e14p|e143|all].
set -u
SRC="$(cd "$(dirname "$0")" && pwd)"
TARGET_ARG="${1:-all}"

if [ -x /root/binutils-2.43/gas/as-new ]; then
  AS=/root/binutils-2.43/gas/as-new
  LD=/root/binutils-2.43/ld/ld-new
  OBJCOPY=/root/binutils-2.43/binutils/objcopy
  OBJDUMP=/root/binutils-2.43/binutils/objdump
  NM=/root/binutils-2.43/binutils/nm-new
  READELF=/root/binutils-2.43/binutils/readelf
elif command -v am33_2.0-linux-gnu-as >/dev/null 2>&1; then
  AS=am33_2.0-linux-gnu-as
  LD=am33_2.0-linux-gnu-ld
  OBJCOPY=am33_2.0-linux-gnu-objcopy
  OBJDUMP=am33_2.0-linux-gnu-objdump
  NM=am33_2.0-linux-gnu-nm
  READELF=am33_2.0-linux-gnu-readelf
else
  echo "ERROR: MN10300/AM33 GNU binutils not found." >&2
  exit 1
fi

build_one() {
  local T="$1"
  local W="/tmp/diptych_$T"
  local LD_FILE="diptych_e14p.ld"
  local AS_FLAGS=""
  local OUT_SUB="$SRC/build/$T"
  if [ "$T" = "e143" ]; then
    LD_FILE="diptych_e143.ld"
    AS_FLAGS="--defsym TARGET_E143=1"
  fi
  rm -rf "$W" && mkdir -p "$W/build" "$OUT_SUB"
  cp "$SRC/diptych.s" "$SRC/$LD_FILE" "$W/" || exit 1
  cd "$W" || exit 1
  "$AS" $AS_FLAGS -o x.o diptych.s || { echo "AS ($T) FAILED"; exit 1; }
  "$LD" --emit-relocs -T "$LD_FILE" -o x.elf x.o || { echo "LD ($T) FAILED"; exit 1; }
  for s in hook_ic hook_str hook_crg hook_crs hook_crb hook_mes text; do
    "$OBJCOPY" -O binary -j ".$s" x.elf "build/$s.bin" || { echo "OBJCOPY $s ($T) FAILED"; exit 1; }
  done
  "$OBJDUMP" -d --insn-width=16 x.elf > build/diptych.dis.txt 2>&1
  "$NM" -n x.elf > build/symbols.txt 2>&1
  "$READELF" -r x.elf > build/relocs.txt 2>&1 || { echo "READELF ($T) FAILED"; exit 1; }
  cp build/* "$OUT_SUB/"
  echo "[ok] assembled $T -> $OUT_SUB ($(stat -c%s build/text.bin) B text, $(stat -c%s build/hook_str.bin) B hook_str)"
}

case "$TARGET_ARG" in
  e14p) build_one e14p ;;
  e143) build_one e143 ;;
  all)  build_one e14p; build_one e143 ;;
  *) echo "Usage: $0 [e14p|e143|all]" >&2; exit 2 ;;
esac
