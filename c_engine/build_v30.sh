#!/bin/bash
set -e
SRC="$(cd "$(dirname "$0")" && pwd)"
CC=/opt/mn10300/bin/mn10300-elf-gcc
AS=/root/binutils-2.43/gas/as-new
LD=/root/binutils-2.43/ld/ld-new
OBJCOPY=/root/binutils-2.43/binutils/objcopy
NM=/root/binutils-2.43/binutils/nm-new
READELF=/root/binutils-2.43/binutils/readelf

W="/tmp/diptych_c_e14p_v30"
OUT="$SRC/../build/e14p"
rm -rf "$W" && mkdir -p "$W/build" "$OUT"

cp "$SRC/diptych_v30_hires.c" "$SRC/../diptych_v30.s" "$SRC/../diptych_e14p.ld" "$W/"
cd "$W"

"$CC" -Os -ffreestanding -fno-builtin -fno-exceptions -fno-asynchronous-unwind-tables \
      -fno-stack-protector -ffixed-r4 -ffixed-r5 -ffixed-r6 -ffixed-r7 \
      -nostdlib -c diptych_v30_hires.c -o c_engine.o

"$AS" -o s_hooks.o diptych_v30.s
"$LD" --emit-relocs -T diptych_e14p.ld -o x.elf s_hooks.o c_engine.o

for s in hook_ic hook_str hook_crg hook_crs hook_crb hook_mes hook_wf text; do
  "$OBJCOPY" -O binary -j ".$s" x.elf "build/$s.bin"
done
"$NM" -n x.elf > build/symbols.txt
"$READELF" -r x.elf > build/relocs.txt
cp build/* "$OUT/"
echo "[ok] linked v0.30 C+ASM e14p -> $OUT ($(stat -c%s build/text.bin) B text)"
