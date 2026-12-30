#include "adept_shim.h"
#include "koreader_client.h"

#include <fulfillment_item.h>
#include <libgourou.h>
#include <libgourou_common.h>
#include <zip.h>

#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace {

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

extern "C" {

void koadept_set_http_callback(KoadeptHttpFn fn) { KoreaderDRMClient::setHttpCallback(fn); }

void* koadept_create(const char* adept_dir) {
    mkdir(adept_dir, 0700); // Ignore failure: likely just "already exists".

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

void koadept_destroy(void* handle) {
    Handle* h = asHandle(handle);
    delete h->processor;
    delete h->client;
    delete h;
}

int koadept_is_activated(void* handle) {
    Handle* h = asHandle(handle);
    return h->processor->getUser()->getPKCS12().length() > 0 ? 1 : 0;
}

int koadept_sign_in(void* handle, const char* adobe_id, const char* password) {
    Handle* h = asHandle(handle);
    try {
        h->processor->signIn(adobe_id, password);
        return 0;
    } catch (gourou::Exception& e) {
        h->lastError = e.what();
        return 1;
    }
}

int koadept_activate_device(void* handle) {
    Handle* h = asHandle(handle);
    try {
        h->processor->activateDevice();
        return 0;
    } catch (gourou::Exception& e) {
        h->lastError = e.what();
        return 1;
    }
}

int koadept_fulfill(void* handle, const char* acsm_path, const char* output_path) {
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

const char* koadept_last_error(void* handle) { return asHandle(handle)->lastError.c_str(); }

} // extern "C"
