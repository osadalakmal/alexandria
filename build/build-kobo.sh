#!/usr/bin/env bash
# Cross-compiles libbookend_adept.so for the Kobo target (arm-kobo-linux-gnueabihf).
#
# Needs CC and CXX already exported to the cross compiler (e.g.
# arm-kobo-linux-gnueabihf-gcc / -g++) -- see .github/workflows/ci.yml, which downloads the
# toolchain .github/workflows/toolchain.yml built and published, or build that workflow's
# steps yourself locally.
#
# None of zlib, OpenSSL, libzip or curl are vendored in this repo (unlike libgourou/
# pugixml/uPDFParser, which are git submodules): they're generic, independently-versioned C
# libraries with their own release cycles, so this script fetches pinned tarballs instead.
# See native/CMakeLists.txt for why they're needed: libgourou's own reference
# DRMProcessorClient (which this build reuses almost unmodified) is written against them --
# curl only because its base-class sendHTTPRequest (dead code for us, since
# KoreaderDRMClient overrides it) still has to compile as part of that same file.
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
CURL_VERSION=8.24.0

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
        # -fPIC: all of these static libs end up linked into our own shared library
        # (libbookend_adept.so), which requires it (confirmed directly: omitting it on
        # libzip/curl failed the final link with "recompile with -fPIC" relocation errors).
        CC="$CC" CFLAGS="-fPIC" AR="$AR" RANLIB="$RANLIB" \
            ./configure --prefix="$BUILD/zlib/install" --static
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

# The legacy provider (RC4, among others -- DRMProcessorClientImpl hard-requires it to load,
# see adept_shim.cpp) is normally a separate loadable module (legacy.so), which a no-shared
# build never produces. `providers/liblegacy.a` has the actual algorithm implementations, but
# not a usable entry point: its own build of legacyprov.c defines a generically-named
# "OSSL_provider_init" (meant only for *.so modules, which have exactly one provider each, so
# no name collision), not "ossl_legacy_provider_init" -- that renaming only happens with
# -DSTATIC_LEGACY defined, which OpenSSL's own build only ever does for its test binaries
# (confirmed directly in Makefile.in), never for liblegacy.a itself. So compile that one file
# ourselves, the same way, and link the resulting object directly (see native/CMakeLists.txt).
if [ ! -f openssl/install/lib/legacyprov_static.o ]; then
    (
        cd openssl/src
        "$CC" -DSTATIC_LEGACY -DOPENSSL_BUILDING_OPENSSL -DNDEBUG -fPIC \
            -I. -Iinclude -Iapps/include -Iproviders/common/include \
            -Iproviders/implementations/include \
            -c -o "$BUILD/openssl/install/lib/legacyprov_static.o" providers/legacyprov.c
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
            -DCMAKE_C_FLAGS="-fPIC" \
            -DZLIB_LIBRARY="$BUILD/zlib/install/lib/libz.a" \
            -DZLIB_INCLUDE_DIR="$BUILD/zlib/install/include"
        cmake --build . -j"$JOBS"
        cmake --install .
    )
fi

echo "== curl $CURL_VERSION =="
if [ ! -f curl/install/lib/libcurl.a ]; then
    fetch "https://curl.se/download/curl-${CURL_VERSION}.tar.gz" curl/src
    (
        cd curl/src
        # Only needed so libgourou's reference drmprocessorclientimpl.cpp (reused almost
        # unmodified -- see native/CMakeLists.txt) compiles and links: its base-class
        # sendHTTPRequest calls real curl functions, even though KoreaderDRMClient
        # overrides that method and this code path is never actually reached at runtime.
        # No protocol support beyond HTTPS is needed for that, so most is disabled.
        CFLAGS="-fPIC" ./configure --host=arm-kobo-linux-gnueabihf --prefix="$BUILD/curl/install" \
            --disable-shared --enable-static \
            --with-openssl="$BUILD/openssl/install" \
            --with-zlib="$BUILD/zlib/install" \
            --without-libpsl --without-brotli --without-zstd --without-nghttp2 \
            --without-librtmp --disable-ldap --disable-ldaps --disable-rtsp \
            --disable-dict --disable-telnet --disable-tftp --disable-pop3 \
            --disable-imap --disable-smtp --disable-gopher --disable-mqtt \
            --disable-manual --disable-docs
        make -j"$JOBS"
        make install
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
        -DOPENSSL_LEGACY_LIB="$BUILD/openssl/src/providers/liblegacy.a" \
        -DOPENSSL_LEGACY_INIT_OBJ="$BUILD/openssl/install/lib/legacyprov_static.o" \
        -DLIBZIP_PREFIX="$BUILD/libzip/install" \
        -DCURL_PREFIX="$BUILD/curl/install"
    cmake --build . -j"$JOBS"
)

mkdir -p "$ROOT/native/build"
cp "$BUILD/native/libbookend_adept.so" "$ROOT/native/build/libbookend_adept.so"
echo "Built $ROOT/native/build/libbookend_adept.so"
