#!/bin/bash
# Builds VeloC 1.8 and the components it needs, each at a fixed tag, into PREFIX.
# The versions are those VeloC 1.8's own auto-install.py names.
# POSIX_IO=rw: the default, direct, uses copy_file_range, which on 8 December
# 2026 failed with EXDEV from /dev/shm to another file system.
set -euo pipefail
PREFIX=$1
SRC=${2:-$(mktemp -d)}
mkdir -p "$PREFIX"
dep() {
  git clone -q -c advice.detachedHead=false -b "$2" --depth 1 "https://github.com/ECP-VeloC/$1.git" "$SRC/$1"
  cmake -S "$SRC/$1" -B "$SRC/$1/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_PREFIX_PATH="$PREFIX" -DENABLE_TESTS=OFF
  cmake --build "$SRC/$1/build" --target install
}
dep KVTree v1.4.0
dep AXL v0.8.0
dep rankstr v0.3.0
dep shuffile v0.3.0
dep redset v0.3.0
dep er v0.4.0
git clone -q -c advice.detachedHead=false -b veloc-1.8 --depth 1 https://github.com/ECP-VeloC/VELOC.git "$SRC/veloc"
test "$(git -C "$SRC/veloc" rev-parse HEAD)" = 977eb74caaace915f47893dc18ed7e15d9837b7a
cmake -S "$SRC/veloc" -B "$SRC/veloc/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_PREFIX_PATH="$PREFIX" \
  -DCOMM_QUEUE=socket_queue -DPOSIX_IO=rw
cmake --build "$SRC/veloc/build" --target install
