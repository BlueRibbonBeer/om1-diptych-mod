#!/bin/bash
set -e
rm -rf /root/gcc-src /root/gcc-build
mkdir -p /root/gcc-src /root/gcc-build
S=/mnt/c/Users/Administrator/Desktop/OMS/om1-diptych-mod/scratch

echo '[1/4] Extracting gcc-14.2.0...'
tar -xf "$S/gcc-14.2.0.tar.xz" -C /root/gcc-src
cd /root/gcc-src/gcc-14.2.0
echo '[2/4] Extracting gmp/mpfr/mpc...'
tar -xf "$S/gmp-6.2.1.tar.bz2" && mv gmp-6.2.1 gmp
tar -xf "$S/mpfr-4.1.0.tar.bz2" && mv mpfr-4.1.0 mpfr
tar -xf "$S/mpc-1.2.1.tar.gz" && mv mpc-1.2.1 mpc

echo '[3/4] Configuring mn10300-elf-gcc (C only, bare-metal)...'
cd /root/gcc-build
/root/gcc-src/gcc-14.2.0/configure \
  --target=mn10300-elf \
  --prefix=/opt/mn10300 \
  --enable-languages=c \
  --without-headers \
  --disable-shared \
  --disable-threads \
  --disable-libssp \
  --disable-libgomp \
  --disable-libquadmath \
  --disable-multilib \
  --disable-nls \
  --disable-werror \
  --with-as=/root/binutils-2.43/gas/as-new \
  --with-ld=/root/binutils-2.43/ld/ld-new >/tmp/gcc_cfg.log 2>&1

echo '[4/4] Building and installing all-gcc...'
make -j"$(nproc)" all-gcc >/tmp/gcc_build.log 2>&1
make install-gcc >>/tmp/gcc_build.log 2>&1
/opt/mn10300/bin/mn10300-elf-gcc --version | head -n 1
echo 'GCC_BUILD_OK'
