#!/usr/bin/env bash
# Builds libbookend_adept.so for THIS machine (the laptop running the sync UI), using its own
# system OpenSSL/libzip/curl/zlib -- see native/CMakeLists.txt's HOST_BUILD option and
# adept_shim.cpp's KOADEPT_HOST_BUILD guards for why this needs none of build-kobo.sh's
# from-source dependency builds or legacy-provider-as-builtin workaround: a normal desktop
# OpenSSL install is shared and ships a real, loadable legacy.so module on disk.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${1:-$ROOT/build/out-desktop}"
mkdir -p "$BUILD"

cmake -S "$ROOT/native" -B "$BUILD" -DHOST_BUILD=ON
cmake --build "$BUILD" -j"$(nproc)"

mkdir -p "$ROOT/native/build"
cp "$BUILD/libbookend_adept.so" "$ROOT/native/build/libbookend_adept_host.so"
echo "Built $ROOT/native/build/libbookend_adept_host.so"
