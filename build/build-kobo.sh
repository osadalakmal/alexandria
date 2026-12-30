#!/usr/bin/env bash
# Cross-compiles libbookend_adept.so for the Kobo target (arm-kobo-linux-gnueabihf).
#
# Run inside the koxtoolchain container (ghcr.io/koreader/koxtoolchain:kobo-latest), after
# sourcing its environment script -- see .github/workflows/ci.yml for the exact command.
# Expects CC and CXX already exported to the cross compiler (e.g.
# arm-kobo-linux-gnueabihf-gcc / -g++).
#
# None of zlib, OpenSSL or libzip are vendored in this repo (unlike libgourou/pugixml/
# uPDFParser, which are git submodules): they're generic, independently-versioned C
# libraries with their own release cycles, so this script fetches pinned tarballs instead.
# See native/CMakeLists.txt for why they're needed: libgourou's own reference
# DRMProcessorClient (which this build reuses almost unmodified) is written against them.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${1:-$ROOT/build/out}"
mkdir -p "$BUILD"
cd "$BUILD"

: "${CC:?CC must be set to the cross compiler, e.g. arm-kobo-linux-gnueabihf-gcc}"
: "${CXX:?CXX must be set to the cross compiler, e.g. arm-kobo-linux-gnueabihf-g++}"
CROSS_PREFIX="${CC%gcc}"
AR="${AR:-${CROSS_PREFIX}ar}"
RANLIB="${RANLIB:-${CROSS_PREFIX}ranlib}"
JOBS="$(nproc)"

ZLIB_VERSION=1.4
OPENSSL_VERSION=3.3.2
LIBZIP_VERSION=1.11.2

fetch() {
    local url="$1" dir="$2"
    if [ ! -d "$dir" ]; then
        mkdir -p "$dir"
        curl -fsSL "$url" | tar xz -C "$dir" --strip-components=1
    fi
}

echo "== zlib $ZLIB_VERSION =="
if [ ! -f zlib/install/lib/libz.a ]; then
    fetch "https://zlib.net/zlib-${ZLIB_VERSION}.tar.gz" zlib/src
    (
        cd zlib/src
        CC="$CC" AR="$AR" RANLIB="$RANLIB" ./configure --prefix="$BUILD/zlib/install" --static
        make -j"$JOBS"
        make install
    )
fi

echo "== OpenSSL $OPENSSL_VERSION =="
if [ ! -f openssl/install/lib/libcrypto.a ]; then
    fetch "https://www.openssl.org/source/openssl-${OPENSSL_VERSION}.tar.gz" openssl/src
    (
        cd openssl/src
        # linux-generic32: a portable, assembly-free 32-bit target meant for exactly this
        # (a cross-compile with no OpenSSL-provided Configure entry for the specific CPU).
        # We don't need the speed of hand-tuned asm for infrequent key ops on small files.
        #
        # Unset CC here: OpenSSL's Configure builds the compiler name itself as
        # "${cross-compile-prefix}gcc", so leaving our own full CC exported doubles the
        # prefix (confirmed directly: it invoked "arm-kobo-linux-gnueabihf-arm-kobo-linux-
        # gnueabihf-gcc", which doesn't exist).
        CC= CXX= ./Configure linux-generic32 no-shared no-tests no-apps no-docs \
            --prefix="$BUILD/openssl/install" --cross-compile-prefix="$CROSS_PREFIX"
        make -j"$JOBS" build_libs
        make install_dev
    )
fi

echo "== libzip $LIBZIP_VERSION =="
if [ ! -f libzip/install/lib/libzip.a ]; then
    fetch "https://libzip.org/download/libzip-${LIBZIP_VERSION}.tar.gz" libzip/src
    mkdir -p libzip/build
    (
        cd libzip/build
        cmake ../src \
            -DCMAKE_SYSTEM_NAME=Linux \
            -DCMAKE_C_COMPILER="$CC" \
            -DCMAKE_INSTALL_PREFIX="$BUILD/libzip/install" \
            -DBUILD_SHARED_LIBS=OFF \
            -DENABLE_COMMONCRYPTO=OFF -DENABLE_GNUTLS=OFF -DENABLE_MBEDTLS=OFF -DENABLE_OPENSSL=OFF \
            -DENABLE_BZIP2=OFF -DENABLE_LZMA=OFF -DENABLE_ZSTD=OFF \
            -DBUILD_TOOLS=OFF -DBUILD_REGRESS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_DOC=OFF \
            -DZLIB_LIBRARY="$BUILD/zlib/install/lib/libz.a" \
            -DZLIB_INCLUDE_DIR="$BUILD/zlib/install/include"
        cmake --build . -j"$JOBS"
        cmake --install .
    )
fi

echo "== bookend_adept =="
mkdir -p native
(
    cd native
    cmake "$ROOT/native" \
        -DCMAKE_SYSTEM_NAME=Linux \
        -DCMAKE_C_COMPILER="$CC" \
        -DCMAKE_CXX_COMPILER="$CXX" \
        -DZLIB_PREFIX="$BUILD/zlib/install" \
        -DOPENSSL_PREFIX="$BUILD/openssl/install" \
        -DLIBZIP_PREFIX="$BUILD/libzip/install"
    cmake --build . -j"$JOBS"
)

mkdir -p "$ROOT/native/build"
cp "$BUILD/native/libbookend_adept.so" "$ROOT/native/build/libbookend_adept.so"
echo "Built $ROOT/native/build/libbookend_adept.so"
