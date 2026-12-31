#include "adept_shim.h"
#include "koreader_client.h"

#include <fulfillment_item.h>
#include <libgourou.h>
#include <libgourou_common.h>
#include <zip.h>

#include <openssl/core.h>
#include <openssl/provider.h>

#include <cstdio>
#include <cstring>
#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <string>
#include <sys/stat.h>
#include <sys/ucontext.h>
#include <unistd.h>
#include <vector>

#ifndef KOADEPT_HOST_BUILD
// Not in any public OpenSSL header (OpenSSL's own test suite declares it the same way --
// see test/endecode_test.c) because the legacy provider is normally a separate loadable
// module (legacy.so), not something an application links directly. We do link it directly
// (see native/CMakeLists.txt's OPENSSL_LEGACY_LIB): our OpenSSL build is static (no-shared),
// so there's no legacy.so on disk at all, and DRMProcessorClientImpl's constructor (reused
// as-is -- see koreader_client.h/.cpp) hard-requires the legacy provider to load, throwing
// gourou::Exception 0x500e otherwise. Confirmed directly: it crashed exactly this way on a
// real Kobo, looking for legacy.so at the build machine's own path. Registering it as a
// builtin here makes OSSL_PROVIDER_load(NULL, "legacy") find it without any dlopen at all.
//
// None of this applies to a KOADEPT_HOST_BUILD (see native/CMakeLists.txt): a normal desktop
// OpenSSL install is shared and ships a real, loadable legacy.so (confirmed on this machine
// at /usr/lib/x86_64-linux-gnu/ossl-modules/legacy.so), so the constructor's own
// OSSL_PROVIDER_load(NULL, "legacy") just works via plain dlopen.
extern "C" OSSL_provider_init_fn ossl_legacy_provider_init;
#endif

namespace {

#ifndef KOADEPT_HOST_BUILD
void ensureLegacyProviderRegistered() {
    static bool registered = (OSSL_PROVIDER_add_builtin(nullptr, "legacy",
                                                          ossl_legacy_provider_init) != 0);
    (void)registered;
}
#endif

// Diagnostic only: a real on-device segfault happens reliably in the widget-close cascade,
// but KOReader's own crash screen only shows its recent debug log, not a native stack trace,
// and there's no gdb available on-device. This writes one straight from the signal handler
// (so only async-signal-safe calls: open/write/close, backtrace_symbols_fd, no std::string/
// std::cout) to a fixed path next to this library, then restores whatever handler was
// already installed (KOReader's own crash screen still needs to run) and re-raises.
char g_crashLogPath[512] = {0};
struct sigaction g_prevSegvAction;
struct sigaction g_prevAbrtAction;

// Async-signal-safe (no snprintf/sprintf): writes "0x" + zero-padded hex straight to fd.
void writeHex(int fd, unsigned long v) {
    char buf[2 + sizeof(v) * 2];
    buf[0] = '0';
    buf[1] = 'x';
    for (size_t i = 0; i < sizeof(v) * 2; i++) {
        unsigned nibble = (v >> (4 * (sizeof(v) * 2 - 1 - i))) & 0xf;
        buf[2 + i] = (nibble < 10) ? ('0' + nibble) : ('a' + nibble - 10);
    }
    write(fd, buf, sizeof(buf));
}

void koadeptCrashHandler(int sig, siginfo_t* info, void* ucontext_ptr) {
    if (g_crashLogPath[0]) {
        int fd = open(g_crashLogPath, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd >= 0) {
            const char* header = (sig == SIGSEGV) ? "\n--- native SIGSEGV ---\n"
                                                   : "\n--- native SIGABRT ---\n";
            write(fd, header, strlen(header));

#if defined(__arm__)
            // backtrace() alone resolved to only this handler's own frame last time (likely
            // because the fault was inside LuaJIT-generated machine code, which has no
            // .ARM.exidx/frame-pointer chain to unwind through) -- read the actual faulting
            // PC/LR straight from the ucontext glibc hands us instead, which doesn't depend
            // on being able to walk the stack at all.
            auto* uc = reinterpret_cast<ucontext_t*>(ucontext_ptr);
            write(fd, "fault_address=", 14);
            writeHex(fd, reinterpret_cast<unsigned long>(info->si_addr));
            write(fd, " pc=", 4);
            writeHex(fd, uc->uc_mcontext.arm_pc);
            write(fd, " lr=", 4);
            writeHex(fd, uc->uc_mcontext.arm_lr);
            write(fd, "\n", 1);
#endif

            void* frames[64];
            int n = backtrace(frames, 64);
            backtrace_symbols_fd(frames, n, fd);

            write(fd, "--- /proc/self/maps ---\n", 25);
            int mapsFd = open("/proc/self/maps", O_RDONLY);
            if (mapsFd >= 0) {
                char buf[4096];
                ssize_t r;
                while ((r = read(mapsFd, buf, sizeof(buf))) > 0) write(fd, buf, r);
                close(mapsFd);
            }

            // The power button triggers an actual hardware power-off, not just a process
            // restart (confirmed: a real repro via the power button left nothing at all in
            // this file, not even up through the writes above, which should otherwise always
            // survive a plain process crash). Force these bytes all the way to the block
            // device now, since once power is actually cut, anything still sitting in the
            // kernel's page cache is gone for good.
            fsync(fd);
            close(fd);
        }
    }
    struct sigaction* prev = (sig == SIGSEGV) ? &g_prevSegvAction : &g_prevAbrtAction;
    sigaction(sig, prev, nullptr);
    raise(sig);
}

void ensureCrashHandlerInstalled(const char* adept_dir) {
    static bool installed = [adept_dir] {
        snprintf(g_crashLogPath, sizeof(g_crashLogPath), "%s/native_crash.log", adept_dir);

        // A real repro produced a 0-byte crash log twice in a row -- even once for a crash
        // that didn't lose power, which the handler's very first write() should've survived
        // regardless of what else went wrong. That points at the handler never reaching its
        // first write() at all, and the classic reason for exactly that is a stack overflow:
        // by default a signal handler runs on the same (already-exhausted) stack that
        // faulted, so just entering the handler -- pushing its own locals -- re-faults
        // before the body's own logic has a chance to run, and a synchronous fault signal
        // that can't be delivered because it's already blocked/pending just kills the
        // process outright. A dedicated alternate signal stack (sigaltstack + SA_ONSTACK)
        // is the standard fix and is correct to use regardless of whether this crash
        // actually is a stack overflow.
        static char altStack[64 * 1024];
        stack_t ss;
        ss.ss_sp = altStack;
        ss.ss_size = sizeof(altStack);
        ss.ss_flags = 0;
        sigaltstack(&ss, nullptr);

        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sa.sa_sigaction = koadeptCrashHandler;
        sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigemptyset(&sa.sa_mask);
        sigaction(SIGSEGV, &sa, &g_prevSegvAction);
        sigaction(SIGABRT, &sa, &g_prevAbrtAction);
        return true;
    }();
    (void)installed;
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
#ifndef KOADEPT_HOST_BUILD
    ensureLegacyProviderRegistered();
#endif
    ensureCrashHandlerInstalled(adept_dir);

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
