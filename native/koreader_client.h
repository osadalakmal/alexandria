#ifndef BOOKEND_KOREADER_CLIENT_H
#define BOOKEND_KOREADER_CLIENT_H

#include <drmprocessorclientimpl.h>

#include "adept_shim.h"

/*
 * libgourou's own reference DRMProcessorClient (see
 * native/third_party/libgourou/utils/drmprocessorclientimpl.{h,cpp}) already implements
 * digest/RSA/AES/RC4/zip against OpenSSL, zlib and libzip -- exactly the libraries this
 * build cross-compiles (see build/build-kobo.sh). The one thing it can't do here is HTTP:
 * it's written against libcurl, which isn't vendored, since KOReader's own Lua
 * (luasocket/luasec) stack already has a working, correctly-configured HTTPS client. So
 * this subclass overrides only sendHTTPRequest, bridging it to a callback the plugin
 * registers at startup; everything else -- the actually tricky crypto/zip correctness --
 * is inherited unmodified from the real, upstream reference client.
 */
class KoreaderDRMClient : public DRMProcessorClientImpl {
public:
    static void setHttpCallback(KoadeptHttpFn fn) { httpCallback_ = fn; }

    std::string sendHTTPRequest(const std::string& URL, const std::string& POSTData,
                                 const std::string& contentType,
                                 std::map<std::string, std::string>* responseHeaders,
                                 int fd, bool resume) override;

private:
    static KoadeptHttpFn httpCallback_;
};

#endif
