#!/bin/bash
set -e
SRC="$(cd "$(dirname "$0")" && pwd)"
CC=/opt/mn10300/bin/mn10300-elf-gcc
AS=/root/binutils-2.43/gas/as-new
LD=/root/binutils-2.43/ld/ld-new
OBJCOPY=/root/binutils-2.43/binutils/objcopy
NM=/root/binutils-2.43/binutils/nm-new
READELF=/root/binutils-2.43/binutils/readelf

W="/tmp/diptych_c_e14p"
OUT="$SRC/../build/e14p"
rm -rf "$W" && mkdir -p "$W/build" "$OUT"

cp "$SRC/diptych_dct_v28.c" "$SRC/../diptych.s" "$SRC/../diptych_e14p.ld" "$W/"
cd "$W"

# Compile freestanding C engine -> pure MN10300 (NO exreg1 / AM33 extended regs!)
# Stock OM-1 E14P has 0 occurrences of movm [...,exreg1] (cf f2).
"$CC" -Os -ffreestanding -fno-builtin -fno-exceptions -fno-asynchronous-unwind-tables \
      -fno-stack-protector -ffixed-r4 -ffixed-r5 -ffixed-r6 -ffixed-r7 \
      -nostdlib -c diptych_dct_v28.c -o c_engine.o

# Assemble diptych.s (hooks + OM-1 fileif_* trampolines)
"$AS" -o s_hooks.o diptych.s

# Link BOTH together with --emit-relocs!
"$LD" --emit-relocs -T diptych_e14p.ld -o x.elf s_hooks.o c_engine.o

for s in hook_ic hook_str hook_crg hook_crs hook_crb hook_mes hook_wf text; do
  "$OBJCOPY" -O binary -j ".$s" x.elf "build/$s.bin"
done
"$NM" -n x.elf > build/symbols.txt
"$READELF" -r x.elf > build/relocs.txt
cp build/* "$OUT/"
echo "[ok] linked C+ASM e14p -> $OUT ($(stat -c%s build/text.bin) B text)"
