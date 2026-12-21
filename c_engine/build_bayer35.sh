#!/bin/bash
# Offline only. Run under WSL with the same toolchain as build_c.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
w=build/bayer35
mkdir -p "$w"
cc=/opt/mn10300/bin/mn10300-elf-gcc
bin=/root/binutils-2.43
flags=(-std=c11 -Wall -Wextra -Werror)
source_pair=(tests/host_bayer35.c c_engine/bayer35.c)
gcc "${flags[@]}" -O3 "${source_pair[@]}" -o "$w/host"
"$w/host" om1test/DIPT34.BIN "$w/patch.raw"
gcc "${flags[@]}" -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -no-pie "${source_pair[@]}" -o "$w/sanitize"
"$w/sanitize" om1test/DIPT34.BIN "$w/checked.raw"
cmp "$w/patch.raw" "$w/checked.raw"
for src in c_engine/bayer35.c tests/mn_bayer35.c; do
    "$cc" "${flags[@]}" -Os -ffreestanding -fno-builtin -fno-stack-protector \
        -fno-asynchronous-unwind-tables -fno-unwind-tables -ffixed-r4 -ffixed-r5 \
        -ffixed-r6 -ffixed-r7 -fstack-usage -c "$src" -o "$w/$(basename "$src" .c).o"
done
"$bin/binutils/size" "$w/bayer35.o"
"$bin/binutils/nm-new" -u "$w/bayer35.o" > "$w/undefined.txt"
test ! -s "$w/undefined.txt"
"$bin/ld/ld-new" -Ttext=0x60010000 -e _test35 -o "$w/test.elf" "$w/mn_bayer35.o" "$w/bayer35.o"
"$bin/binutils/objdump" -d "$w/test.elf" > "$w/test.dis"
if grep -Eq 'exreg1|\br[4567]\b' "$w/test.dis"; then
    printf 'Extended register use detected\n' >&2
    exit 1
fi
"$bin/binutils/objcopy" -O binary "$w/test.elf" "$w/test.bin"
"$bin/binutils/nm-new" -n "$w/test.elf" > "$w/symbols.txt"
