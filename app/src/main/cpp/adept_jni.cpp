#include <jni.h>

#include <libgourou.h>
#include <libgourou_common.h>
#include <fulfillment_item.h>

#include "android_client.h"

namespace {

struct Processor {
    AndroidDRMClient* client;
    gourou::DRMProcessor* processor;
};

Processor* asProcessor(jlong handle) { return reinterpret_cast<Processor*>(static_cast<intptr_t>(handle)); }

std::string jstringToStd(JNIEnv* env, jstring s) {
    const char* chars = env->GetStringUTFChars(s, nullptr);
    std::string out = chars;
    env->ReleaseStringUTFChars(s, chars);
    return out;
}

void throwAdeptException(JNIEnv* env, const gourou::Exception& e) {
    jclass cls = env->FindClass("com/osadalakmal/bookend/acsm/AdeptNativeException");
    env->ThrowNew(cls, e.what());
}

} // namespace

extern "C" {

JNIEXPORT jlong JNICALL
Java_com_osadalakmal_bookend_acsm_NativeAdept_createProcessor(JNIEnv* env, jobject, jstring jAdeptDir) {
    std::string adeptDir = jstringToStd(env, jAdeptDir);
    auto* client = new AndroidDRMClient();
    client->setEnv(env);
    try {
        gourou::DRMProcessor* processor =
            gourou::DRMProcessor::createDRMProcessor(client, /*randomSerial=*/true, adeptDir);
        auto* handle = new Processor{client, processor};
        return reinterpret_cast<jlong>(handle);
    } catch (gourou::Exception& e) {
        delete client;
        throwAdeptException(env, e);
        return 0;
    }
}

JNIEXPORT void JNICALL
Java_com_osadalakmal_bookend_acsm_NativeAdept_destroyProcessor(JNIEnv*, jobject, jlong handle) {
    Processor* p = asProcessor(handle);
    delete p->processor;
    delete p->client;
    delete p;
}

JNIEXPORT jboolean JNICALL
Java_com_osadalakmal_bookend_acsm_NativeAdept_isActivated(JNIEnv* env, jobject, jlong handle) {
    Processor* p = asProcessor(handle);
    p->client->setEnv(env);
    return p->processor->getUser()->getPKCS12().length() > 0;
}

JNIEXPORT void JNICALL
Java_com_osadalakmal_bookend_acsm_NativeAdept_signIn(JNIEnv* env, jobject, jlong handle, jstring jAdobeId,
                                                       jstring jPassword) {
    Processor* p = asProcessor(handle);
    p->client->setEnv(env);
    try {
        p->processor->signIn(jstringToStd(env, jAdobeId), jstringToStd(env, jPassword));
    } catch (gourou::Exception& e) {
        throwAdeptException(env, e);
    }
}

JNIEXPORT void JNICALL
Java_com_osadalakmal_bookend_acsm_NativeAdept_activateDevice(JNIEnv* env, jobject, jlong handle) {
    Processor* p = asProcessor(handle);
    p->client->setEnv(env);
    try {
        p->processor->activateDevice();
    } catch (gourou::Exception& e) {
        throwAdeptException(env, e);
    }
}

// Fulfills the ACSM at acsmPath, refuses anything that isn't an EPUB, downloads it to
// outputPath, and returns getResource() (the book's URN) for logging. Whether the result
// is actually DRM-free is checked afterwards in Kotlin (LibgourouFulfiller), by inspecting
// the downloaded EPUB's META-INF/encryption.xml.
JNIEXPORT jstring JNICALL
Java_com_osadalakmal_bookend_acsm_NativeAdept_fulfillAndDownload(JNIEnv* env, jobject, jlong handle,
                                                                   jstring jAcsmPath, jstring jOutputPath) {
    Processor* p = asProcessor(handle);
    p->client->setEnv(env);
    gourou::FulfillmentItem* item = nullptr;
    try {
        item = p->processor->fulfill(jstringToStd(env, jAcsmPath));

        std::string format = item->getMetadata("format");
        if (format.find("application/pdf") != std::string::npos) {
            delete item;
            jclass cls = env->FindClass("com/osadalakmal/bookend/acsm/AdeptNativeException");
            env->ThrowNew(cls, "PDF ACSM tickets aren't supported yet, only EPUB.");
            return nullptr;
        }

        std::string outputPath = jstringToStd(env, jOutputPath);
        p->processor->download(item, outputPath);
        std::string resource = item->getResource();
        delete item;
        return env->NewStringUTF(resource.c_str());
    } catch (gourou::Exception& e) {
        delete item;
        throwAdeptException(env, e);
        return nullptr;
    }
}

} // extern "C"
