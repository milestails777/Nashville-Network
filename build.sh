#!/bin/bash
# Usage: ./build.sh /path/to/litehtml-0.10 /path/to/mbedtls-3.6.x
set -e
cd "$(dirname "$0")"
LH=$(realpath "$1"); MB=$(realpath "$2")
B=$(mktemp -d)                      # fresh object directory for every build
CXX=i686-w64-mingw32-g++; CC=i686-w64-mingw32-gcc
FL="-Os -march=i586 -D_WIN32_WINNT=0x0400 -DWINVER=0x0400 -ffunction-sections -fdata-sections"
CXXNT="-std=c++17 -fno-threadsafe-statics"
MBI="-I$MB/include -Isrc -DMBEDTLS_USER_CONFIG_FILE=\\\"mbed_user.h\\\""
LHI="-I$LH/include -I$LH/include/litehtml -I$LH/src -I$LH/src/gumbo/include -I$LH/src/gumbo/include/gumbo"
{
  for f in "$MB"/library/*.c; do echo "$CC $FL $MBI -c $f -o $B/mb_$(basename "$f" .c).o"; done
  for f in "$LH"/src/gumbo/*.c; do echo "$CC $FL -std=c99 $LHI -c $f -o $B/gu_$(basename "$f" .c).o"; done
  for f in "$LH"/src/*.cpp; do echo "$CXX $FL $CXXNT -DLITEHTML_NO_THREADS $LHI -c $f -o $B/lh_$(basename "$f" .cpp).o"; done
  echo "$CXX $FL $CXXNT $MBI $LHI -Igen -c src/net.cpp -o $B/net.o"
  echo "$CXX $FL $CXXNT $LHI -Isrc -c src/main.cpp -o $B/main.o"
  echo "$CC $FL -c src/nt4compat.c -o $B/nt4compat.o"
} > "$B/jobs"
tr '\n' '\0' < "$B/jobs" | xargs -0 -P "$(nproc)" -I{} sh -c '{}'
mkdir -p dist
$CXX "$B"/*.o -o dist/ntbrowser.exe -mwindows -static -s -Wl,--gc-sections \
  -Wl,--major-os-version=4,--minor-os-version=0,--major-subsystem-version=4,--minor-subsystem-version=0 \
  -lws2_32 -ladvapi32 -lgdi32 -luser32
ls -l dist/ntbrowser.exe
