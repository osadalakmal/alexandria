cmake_minimum_required(VERSION 3.16)
project(bookend_adept)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Hide every symbol by default (OpenSSL/curl/libzip/libgourou's own, all statically linked
# in below) except this library's own C API -- see bookend_adept.map, applied to the final
# target further down, for why: KOReader's own process already has its own libcrypto, and
# generically-named C symbols (RC4_set_key, EVP_*, ...) exported from here too would risk
# colliding with it at runtime.
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

set(LIBGOUROU_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/libgourou)
set(PUGIXML_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/pugixml)
set(UPDFPARSER_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/uPDFParser)

# Set by build/build-desktop.sh: builds this against the HOST's own, normal (dynamically
# linked, shared) system OpenSSL/libzip/curl/zlib instead of cross-compiling the Kobo's.
# A normal desktop OpenSSL install ships a real, loadable legacy.so module on disk (confirmed:
# /usr/lib/x86_64-linux-gnu/ossl-modules/legacy.so on this machine), so DRMProcessorClientImpl's
# constructor's own OSSL_PROVIDER_load(NULL, "legacy") just works via normal dlopen -- none of
# the builtin-registration machinery in adept_shim.cpp (needed only because the Kobo's OpenSSL
# is built no-shared) applies here.
option(HOST_BUILD "Build for this machine's own system libraries, not cross-compiled for Kobo" OFF)

if(HOST_BUILD)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(OPENSSL_PC REQUIRED openssl)
    pkg_check_modules(LIBZIP_PC REQUIRED libzip)
    pkg_check_modules(CURL_PC REQUIRED libcurl)
    find_package(ZLIB REQUIRED)
else()
    if(NOT ZLIB_PREFIX OR NOT OPENSSL_PREFIX OR NOT LIBZIP_PREFIX OR NOT CURL_PREFIX
       OR NOT OPENSSL_LEGACY_LIB OR NOT OPENSSL_LEGACY_INIT_OBJ)
        message(FATAL_ERROR
            "Pass -DZLIB_PREFIX=... -DOPENSSL_PREFIX=... -DLIBZIP_PREFIX=... -DCURL_PREFIX=..., "
            "each a cross-built install prefix with include/ and lib/ underneath, plus "
            "-DOPENSSL_LEGACY_LIB=.../providers/liblegacy.a and -DOPENSSL_LEGACY_INIT_OBJ=... "
            "(see adept_shim.cpp and build/build-kobo.sh for why both are needed to statically "
            "register the legacy provider as a builtin -- a no-shared OpenSSL build never "
            "produces the loadable legacy.so module DRMProcessorClientImpl's constructor "
            "otherwise hard-requires), or pass -DHOST_BUILD=ON to use this machine's own "
            "system libraries instead (see build/build-desktop.sh).")
    endif()
endif()

add_library(pugixml STATIC ${PUGIXML_DIR}/src/pugixml.cpp)
target_include_directories(pugixml PUBLIC ${PUGIXML_DIR}/src)

# Only used by libgourou's PDF branch (download()'s PDF path, removePDFDRM), which this
# app never takes: koadept_fulfill() refuses PDF tickets before calling download() at all.
# Still needed to compile libgourou.cpp, which #includes <uPDFParser.h> unconditionally.
add_library(updfparser STATIC
    ${UPDFPARSER_DIR}/src/uPDFParser.cpp
    ${UPDFPARSER_DIR}/src/uPDFTypes.cpp
)
target_include_directories(updfparser PUBLIC ${UPDFPARSER_DIR}/include)

add_library(gourou STATIC
    ${LIBGOUROU_DIR}/src/bytearray.cpp
    ${LIBGOUROU_DIR}/src/device.cpp
    ${LIBGOUROU_DIR}/src/fulfillment_item.cpp
    ${LIBGOUROU_DIR}/src/libgourou.cpp
    ${LIBGOUROU_DIR}/src/loan_token.cpp
    ${LIBGOUROU_DIR}/src/user.cpp
)
target_include_directories(gourou PUBLIC ${LIBGOUROU_DIR}/include)
target_link_libraries(gourou PUBLIC pugixml updfparser)

# libgourou's own reference DRMProcessorClient (utils/), reused as-is except for HTTP --
# see koreader_client.h/.cpp. Needs OpenSSL and libzip, cross-compiled by
# build/build-kobo.sh since koreader-base doesn't vendor either for the Kobo target.
add_library(koreader_client STATIC
    ${LIBGOUROU_DIR}/utils/drmprocessorclientimpl.cpp
    koreader_client.cpp
)
if(HOST_BUILD)
    target_include_directories(koreader_client PUBLIC
        ${LIBGOUROU_DIR}/utils
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${OPENSSL_PC_INCLUDE_DIRS}
        ${LIBZIP_PC_INCLUDE_DIRS}
        ${CURL_PC_INCLUDE_DIRS}
    )
else()
    target_include_directories(koreader_client PUBLIC
        ${LIBGOUROU_DIR}/utils
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${OPENSSL_PREFIX}/include
        ${LIBZIP_PREFIX}/include
        ${ZLIB_PREFIX}/include
        ${CURL_PREFIX}/include
    )
endif()
target_link_libraries(koreader_client PUBLIC gourou)

add_library(bookend_adept SHARED adept_shim.cpp)
target_include_directories(bookend_adept PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
if(HOST_BUILD)
    target_compile_definitions(bookend_adept PRIVATE KOADEPT_HOST_BUILD=1)
endif()
target_link_options(bookend_adept PRIVATE
    "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/bookend_adept.map")
set_target_properties(bookend_adept PROPERTIES LINK_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/bookend_adept.map)
if(HOST_BUILD)
    target_link_libraries(bookend_adept PRIVATE
        koreader_client
        ${CURL_PC_LIBRARIES}
        ${LIBZIP_PC_LIBRARIES}
        ${OPENSSL_PC_LIBRARIES}
        ZLIB::ZLIB
        dl
        pthread
    )
    target_link_directories(bookend_adept PRIVATE
        ${CURL_PC_LIBRARY_DIRS} ${LIBZIP_PC_LIBRARY_DIRS} ${OPENSSL_PC_LIBRARY_DIRS})
else()
    target_link_libraries(bookend_adept PRIVATE
        koreader_client
        ${CURL_PREFIX}/lib/libcurl.a
        ${LIBZIP_PREFIX}/lib/libzip.a
        ${OPENSSL_LEGACY_INIT_OBJ}
        ${OPENSSL_LEGACY_LIB}
        ${OPENSSL_PREFIX}/lib/libssl.a
        ${OPENSSL_PREFIX}/lib/libcrypto.a
        ${ZLIB_PREFIX}/lib/libz.a
        dl
        pthread
    )
endif()
