#include "adept_shim.h"
#include "koreader_client.h"

#include <fulfillment_item.h>
#include <libgourou.h>
#include <libgourou_common.h>
#include <zip.h>

#include <openssl/core.h>
#include <openssl/provider.h>

#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <vector>

// Not in any public OpenSSL header (OpenSSL's own test suite declares it the same way --
// see test/endecode_test.c) because the legacy provider is normally a separate loadable
// module (legacy.so), not something an application links directly. We do link it directly
// (see native/CMakeLists.txt's OPENSSL_LEGACY_LIB): our OpenSSL build is static (no-shared),
// so there's no legacy.so on disk at all, and DRMProcessorClientImpl's constructor (reused
// as-is -- see koreader_client.h/.cpp) hard-requires the legacy provider to load, throwing
// gourou::Exception 0x500e otherwise. Confirmed directly: it crashed exactly this way on a
// real Kobo, looking for legacy.so at the build machine's own path. Registering it as a
// builtin here makes OSSL_PROVIDER_load(NULL, "legacy") find it without any dlopen at all.
extern "C" OSSL_provider_init_fn ossl_legacy_provider_init;

namespace {

void ensureLegacyProviderRegistered() {
    static bool registered = (OSSL_PROVIDER_add_builtin(nullptr, "legacy",
                                                          ossl_legacy_provider_init) != 0);
    (void)registered;
}

struct Handle {
    KoreaderDRMClient* client = nullptr;
    gourou::DRMProcessor* processor = nullptr;
    std::string lastError;
};

Handle* asHandle(void* h) { return reinterpret_cast<Handle*>(h); }

// True if the EPUB actually encrypts any resource (vs. just carrying a rights.xml), same
// check LibgourouFulfiller.kt did on Android/desktop -- done here with libzip, which this
// build already links, so the Lua side doesn't need its own archive-reading code.
bool isEpubProtected(const char* path) {
    int errorp = 0;
    zip_t* zip = zip_open(path, ZIP_RDONLY, &errorp);
    if (!zip) return true; // Can't confirm it's safe, so don't keep it.

    zip_int64_t idx = zip_name_locate(zip, "META-INF/encryption.xml", 0);
    bool result = false;
    if (idx >= 0) {
        zip_stat_t st;
        if (zip_stat_index(zip, idx, 0, &st) == 0 && st.size > 0) {
            std::vector<char> buf(st.size);
            zip_file_t* f = zip_fopen_index(zip, idx, 0);
            if (f) {
                zip_fread(f, buf.data(), st.size);
                zip_fclose(f);
                result = std::string(buf.data(), buf.size()).find("CipherReference") != std::string::npos;
            } else {
                result = true;
            }
        }
    }
    zip_close(zip);
    return result;
}

} // namespace

// Explicit default visibility: native/CMakeLists.txt sets hidden visibility as the default
// for everything in this library (so OpenSSL/curl/libzip/libgourou's own symbols, statically
// linked in, don't leak out and collide with KOReader's own libcrypto.so.57 -- see
// bookend_adept.map), so our own public API has to opt back in explicitly.
#define KOADEPT_API __attribute__((visibility("default")))

extern "C" {

KOADEPT_API void koadept_set_http_callback(KoadeptHttpFn fn) { KoreaderDRMClient::setHttpCallback(fn); }

KOADEPT_API void* koadept_create(const char* adept_dir) {
    mkdir(adept_dir, 0700); // Ignore failure: likely just "already exists".
    ensureLegacyProviderRegistered();

    auto* client = new KoreaderDRMClient();
    try {
        gourou::DRMProcessor* processor =
            gourou::DRMProcessor::createDRMProcessor(client, /*randomSerial=*/true, adept_dir);
        auto* h = new Handle();
        h->client = client;
        h->processor = processor;
        return h;
    } catch (gourou::Exception&) {
        delete client;
        return nullptr;
    }
}

KOADEPT_API void koadept_destroy(void* handle) {
    Handle* h = asHandle(handle);
    delete h->processor; // Only touches device/user, confirmed never the client.

    // Deliberately leak h->client (and so never run ~DRMProcessorClientImpl, reused
    // reference code -- see koreader_client.h). Its destructor unconditionally calls
    // OSSL_PROVIDER_unload() on the legacy provider we registered as an OpenSSL builtin
    // (see ensureLegacyProviderRegistered() above); on the real device that unload crashed
    // KOReader with a segfault on every widget-close/USBMS/reboot, confirmed via its own
    // crash.log reliably stopping right after "AutoSuspend: onCloseWidget". The legacy
    // provider is a single process-wide registration anyway (guarded by a static bool), and
    // this handle is a once-per-process singleton created at plugin init, so leaking it for
    // the rest of the process's life is harmless.
    delete h;
}

KOADEPT_API int koadept_is_activated(void* handle) {
    Handle* h = asHandle(handle);
    return h->processor->getUser()->getPKCS12().length() > 0 ? 1 : 0;
}

KOADEPT_API int koadept_sign_in(void* handle, const char* adobe_id, const char* password) {
    Handle* h = asHandle(handle);
    try {
        h->processor->signIn(adobe_id, password);
        return 0;
    } catch (gourou::Exception& e) {
        h->lastError = e.what();
        return 1;
    }
}

KOADEPT_API int koadept_activate_device(void* handle) {
    Handle* h = asHandle(handle);
    try {
        h->processor->activateDevice();
        return 0;
    } catch (gourou::Exception& e) {
        h->lastError = e.what();
        return 1;
    }
}

KOADEPT_API int koadept_fulfill(void* handle, const char* acsm_path, const char* output_path) {
    Handle* h = asHandle(handle);
    gourou::FulfillmentItem* item = nullptr;
    try {
        item = h->processor->fulfill(acsm_path);

        std::string format = item->getMetadata("format");
        if (format.find("application/pdf") != std::string::npos) {
            delete item;
            h->lastError = "PDF ACSM tickets aren't supported, only EPUB.";
            return 1;
        }

        h->processor->download(item, output_path);
        delete item;

        if (isEpubProtected(output_path)) {
            remove(output_path);
            h->lastError = "This book is still copy-protected, so it can't be kept.";
            return 3;
        }
        return 0;
    } catch (gourou::Exception& e) {
        delete item;
        h->lastError = e.what();
        return 2;
    }
}

KOADEPT_API const char* koadept_last_error(void* handle) { return asHandle(handle)->lastError.c_str(); }

} // extern "C"
