cmake_minimum_required(VERSION 3.22)
project(bookend_adept)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(LIBGOUROU_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/libgourou)
set(PUGIXML_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/pugixml)
set(UPDFPARSER_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/uPDFParser)

add_library(pugixml STATIC ${PUGIXML_DIR}/src/pugixml.cpp)
target_include_directories(pugixml PUBLIC ${PUGIXML_DIR}/src)

# Only used by libgourou's PDF branch (download()'s PDF path, removePDFDRM), which this
# app never takes: it refuses PDF ACSM tickets before calling download() at all. Still
# needed to compile libgourou.cpp, which #includes <uPDFParser.h> unconditionally.
add_library(updfparser STATIC
    ${UPDFPARSER_DIR}/src/uPDFParser.cpp
    ${UPDFPARSER_DIR}/src/uPDFTypes.cpp
)
target_include_directories(updfparser PUBLIC ${UPDFPARSER_DIR}/include)

# libgourou's own CMakeLists/Makefile pull in libcurl, OpenSSL and libzip for its
# reference client (utils/drmprocessorclientimpl.cpp). We don't use that client: our
# DRMProcessorClient (android_client.cpp) calls back into Kotlin for HTTP, crypto and
# zip instead, so we compile only the protocol sources, not the utils/ reference client.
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

add_library(bookend_adept SHARED
    android_client.cpp
    adept_jni.cpp
)
target_link_libraries(bookend_adept PRIVATE gourou log)
