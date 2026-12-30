#ifndef BOOKEND_ADEPT_SHIM_H
#define BOOKEND_ADEPT_SHIM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A pending HTTP request, built from libgourou's own sendHTTPRequest() call. */
typedef struct {
    const char* url;
    const char* post_data;    /* NULL for a GET */
    int post_len;
    const char* content_type; /* NULL if none */
} KoadeptHttpRequest;

/* Filled in by the callback. body is malloc'd by the callback; the native side frees it
   after copying it out, the same convention used for every other buffer crossing this
   boundary (see extract*Key in the reference client). */
typedef struct {
    int ok; /* 1 on success, 0 on failure (see error) */
    uint8_t* body;
    int body_len;
    char content_type[128]; /* "" if none */
    char error[256];        /* set when ok == 0 */
} KoadeptHttpResponse;

typedef void (*KoadeptHttpFn)(const KoadeptHttpRequest* req, KoadeptHttpResponse* resp);

/*
 * Must be called once before koadept_create(). No libcurl is vendored here (see
 * native/CMakeLists.txt and build/build-kobo.sh for why); the plugin supplies this,
 * backed by KOReader's own luasocket/luasec HTTPS stack, which already works correctly
 * on-device. Everything else libgourou's reference client needs (digest, RSA, AES, RC4,
 * zip) is linked in directly against OpenSSL/libzip/zlib -- see koreader_client.h.
 */
void koadept_set_http_callback(KoadeptHttpFn fn);

/* adept_dir holds device.xml, devicesalt and activation.xml; created if missing.
   Returns NULL on failure. */
void* koadept_create(const char* adept_dir);
void koadept_destroy(void* handle);
int koadept_is_activated(void* handle); /* 1/0 */
int koadept_sign_in(void* handle, const char* adobe_id, const char* password);     /* 0 = ok */
int koadept_activate_device(void* handle);                                          /* 0 = ok */
/* Returns 0 on success, 1 if the ticket is a PDF (unsupported here), 2 on any other
   failure, 3 if the download succeeded but the book is still copy-protected (the file is
   deleted in that case; see isEpubProtected() in adept_shim.cpp). */
int koadept_fulfill(void* handle, const char* acsm_path, const char* output_path);
/* Valid until the next call on the same handle, or koadept_destroy. */
const char* koadept_last_error(void* handle);

#ifdef __cplusplus
}
#endif

#endif
