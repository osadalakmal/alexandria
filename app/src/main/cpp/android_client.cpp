#include "android_client.h"

#include <cstdlib>
#include <cstring>
#include <libgourou_common.h>
#include <map>
#include <unistd.h>
#include <vector>

namespace {

constexpr const char* kClientClass = "com/osadalakmal/bookend/acsm/AdeptClient";

jclass gClientClass = nullptr;

jclass clientClass(JNIEnv* env) {
    if (!gClientClass) {
        jclass local = env->FindClass(kClientClass);
        gClientClass = (jclass) env->NewGlobalRef(local);
        env->DeleteLocalRef(local);
    }
    return gClientClass;
}

// Throws a gourou::Exception if a Java exception is pending, after clearing it.
void checkException(JNIEnv* env) {
    if (!env->ExceptionCheck()) return;
    jthrowable t = env->ExceptionOccurred();
    env->ExceptionClear();
    jclass throwableClass = env->GetObjectClass(t);
    jmethodID toString = env->GetMethodID(throwableClass, "toString", "()Ljava/lang/String;");
    std::string message = "Java exception";
    if (toString) {
        auto jmsg = (jstring) env->CallObjectMethod(t, toString);
        if (jmsg) {
            const char* chars = env->GetStringUTFChars(jmsg, nullptr);
            message = chars;
            env->ReleaseStringUTFChars(jmsg, chars);
        }
    }
    env->DeleteLocalRef(t);
    env->DeleteLocalRef(throwableClass);
    EXCEPTION(gourou::CLIENT_GENERIC_EXCEPTION, message);
}

jbyteArray toJByteArray(JNIEnv* env, const unsigned char* data, unsigned int length) {
    jbyteArray arr = env->NewByteArray((jsize) length);
    if (length) env->SetByteArrayRegion(arr, 0, (jsize) length, (const jbyte*) data);
    return arr;
}

jbyteArray toJByteArray(JNIEnv* env, const std::string& s) {
    return toJByteArray(env, (const unsigned char*) s.data(), (unsigned int) s.size());
}

// Copies a jbyteArray into a vector; empty vector for null.
std::vector<unsigned char> fromJByteArray(JNIEnv* env, jbyteArray arr) {
    if (!arr) return {};
    jsize len = env->GetArrayLength(arr);
    std::vector<unsigned char> out(len);
    if (len) env->GetByteArrayRegion(arr, 0, len, (jbyte*) out.data());
    env->DeleteLocalRef(arr);
    return out;
}

jstring toJString(JNIEnv* env, const std::string& s) {
    return env->NewStringUTF(s.c_str());
}

jmethodID staticMethod(JNIEnv* env, const char* name, const char* sig) {
    jmethodID m = env->GetStaticMethodID(clientClass(env), name, sig);
    if (!m) EXCEPTION(gourou::CLIENT_GENERIC_EXCEPTION, "Missing AdeptClient." << name);
    return m;
}

// Handle registries: libgourou deals in opaque void* handles for long-lived native-side
// state (digest contexts, RSA keys, zip files). The real state lives in Kotlin; here we
// just hand back the jlong Kotlin gave us, reinterpreted as a pointer.
void* toHandle(jlong id) { return reinterpret_cast<void*>(static_cast<intptr_t>(id)); }
jlong fromHandle(void* handle) { return static_cast<jlong>(reinterpret_cast<intptr_t>(handle)); }

std::string mapDigestName(const std::string& name) {
    if (name == "SHA1" || name == "sha1") return "SHA-1";
    if (name == "SHA256" || name == "sha256") return "SHA-256";
    if (name == "MD5" || name == "md5") return "MD5";
    return name;
}

} // namespace

void* AndroidDRMClient::createDigest(const std::string& digestName) {
    jmethodID m = staticMethod(env_, "createDigest", "(Ljava/lang/String;)J");
    jlong handle = env_->CallStaticLongMethod(clientClass(env_), m, toJString(env_, mapDigestName(digestName)));
    checkException(env_);
    return toHandle(handle);
}

void AndroidDRMClient::digestUpdate(void* handler, unsigned char* data, unsigned int length) {
    jmethodID m = staticMethod(env_, "digestUpdate", "(J[B)V");
    env_->CallStaticVoidMethod(clientClass(env_), m, fromHandle(handler), toJByteArray(env_, data, length));
    checkException(env_);
}

void AndroidDRMClient::digestFinalize(void* handler, unsigned char* digestOut) {
    jmethodID m = staticMethod(env_, "digestFinalize", "(J)[B");
    auto result = (jbyteArray) env_->CallStaticObjectMethod(clientClass(env_), m, fromHandle(handler));
    checkException(env_);
    std::vector<unsigned char> bytes = fromJByteArray(env_, result);
    memcpy(digestOut, bytes.data(), bytes.size());
}

void AndroidDRMClient::digest(const std::string& digestName, unsigned char* data, unsigned int length,
                               unsigned char* digestOut) {
    jmethodID m = staticMethod(env_, "digest", "(Ljava/lang/String;[B)[B");
    auto result = (jbyteArray) env_->CallStaticObjectMethod(
        clientClass(env_), m, toJString(env_, mapDigestName(digestName)), toJByteArray(env_, data, length));
    checkException(env_);
    std::vector<unsigned char> bytes = fromJByteArray(env_, result);
    memcpy(digestOut, bytes.data(), bytes.size());
}

void AndroidDRMClient::randBytes(unsigned char* bytesOut, unsigned int length) {
    jmethodID m = staticMethod(env_, "randomBytes", "(I)[B");
    auto result = (jbyteArray) env_->CallStaticObjectMethod(clientClass(env_), m, (jint) length);
    checkException(env_);
    std::vector<unsigned char> bytes = fromJByteArray(env_, result);
    memcpy(bytesOut, bytes.data(), bytes.size());
}

std::string AndroidDRMClient::sendHTTPRequest(const std::string& URL, const std::string& POSTData,
                                               const std::string& contentType,
                                               std::map<std::string, std::string>* responseHeaders,
                                               int fd, bool resume) {
    jmethodID m = staticMethod(env_, "httpRequest", "(Ljava/lang/String;[BLjava/lang/String;Z)[B");
    jbyteArray postData = POSTData.empty() ? nullptr : toJByteArray(env_, POSTData);
    jstring ct = contentType.empty() ? nullptr : toJString(env_, contentType);
    auto result = (jbyteArray) env_->CallStaticObjectMethod(
        clientClass(env_), m, toJString(env_, URL), postData, ct, (jboolean) resume);
    checkException(env_);

    if (responseHeaders) {
        jmethodID ctMethod = staticMethod(env_, "lastContentType", "()Ljava/lang/String;");
        auto jct = (jstring) env_->CallStaticObjectMethod(clientClass(env_), ctMethod);
        checkException(env_);
        if (jct) {
            const char* chars = env_->GetStringUTFChars(jct, nullptr);
            (*responseHeaders)["Content-Type"] = chars;
            env_->ReleaseStringUTFChars(jct, chars);
            env_->DeleteLocalRef(jct);
        }
    }

    std::vector<unsigned char> bytes = fromJByteArray(env_, result);
    if (fd != 0) {
        // libgourou opened (and lseek'd, if resuming) fd itself and closes it after this
        // returns; we just write into it with plain POSIX write(), portable to Android and
        // desktop Linux alike, rather than bridging the raw fd through JNI.
        size_t written = 0;
        while (written < bytes.size()) {
            ssize_t n = write(fd, bytes.data() + written, bytes.size() - written);
            if (n <= 0) EXCEPTION(gourou::CLIENT_GENERIC_EXCEPTION, "write() to fd failed");
            written += (size_t) n;
        }
        return {};
    }
    return {bytes.begin(), bytes.end()};
}

void AndroidDRMClient::RSAPrivateEncrypt(const unsigned char* RSAKey, unsigned int RSAKeyLength,
                                          const RSA_KEY_TYPE keyType, const std::string& password,
                                          const unsigned char* data, unsigned dataLength,
                                          unsigned char* res) {
    if (keyType != RSA_KEY_PKCS12)
        EXCEPTION(gourou::CLIENT_BAD_PARAM, "RSAPrivateEncrypt: unsupported key type " << keyType);
    jmethodID m = staticMethod(env_, "rsaPrivateEncryptPkcs12", "([BLjava/lang/String;[B)[B");
    auto result = (jbyteArray) env_->CallStaticObjectMethod(
        clientClass(env_), m, toJByteArray(env_, RSAKey, RSAKeyLength), toJString(env_, password),
        toJByteArray(env_, data, dataLength));
    checkException(env_);
    std::vector<unsigned char> bytes = fromJByteArray(env_, result);
    memcpy(res, bytes.data(), bytes.size());
}

void AndroidDRMClient::RSAPrivateDecrypt(const unsigned char* RSAKey, unsigned int RSAKeyLength,
                                          const RSA_KEY_TYPE keyType, const std::string& password,
                                          const unsigned char* data, unsigned dataLength,
                                          unsigned char* res) {
    if (keyType != RSA_KEY_PKCS12)
        EXCEPTION(gourou::CLIENT_BAD_PARAM, "RSAPrivateDecrypt: unsupported key type " << keyType);
    jmethodID m = staticMethod(env_, "rsaPrivateDecryptPkcs12", "([BLjava/lang/String;[B)[B");
    auto result = (jbyteArray) env_->CallStaticObjectMethod(
        clientClass(env_), m, toJByteArray(env_, RSAKey, RSAKeyLength), toJString(env_, password),
        toJByteArray(env_, data, dataLength));
    checkException(env_);
    std::vector<unsigned char> bytes = fromJByteArray(env_, result);
    memcpy(res, bytes.data(), bytes.size());
}

void AndroidDRMClient::RSAPublicEncrypt(const unsigned char* RSAKey, unsigned int RSAKeyLength,
                                         const RSA_KEY_TYPE keyType,
                                         const unsigned char* data, unsigned dataLength,
                                         unsigned char* res) {
    if (keyType != RSA_KEY_X509)
        EXCEPTION(gourou::CLIENT_BAD_PARAM, "RSAPublicEncrypt: unsupported key type " << keyType);
    jmethodID m = staticMethod(env_, "rsaPublicEncryptX509", "([B[B)[B");
    auto result = (jbyteArray) env_->CallStaticObjectMethod(
        clientClass(env_), m, toJByteArray(env_, RSAKey, RSAKeyLength), toJByteArray(env_, data, dataLength));
    checkException(env_);
    std::vector<unsigned char> bytes = fromJByteArray(env_, result);
    memcpy(res, bytes.data(), bytes.size());
}

void* AndroidDRMClient::generateRSAKey(int keyLengthBits) {
    jmethodID m = staticMethod(env_, "generateRsaKey", "(I)J");
    jlong handle = env_->CallStaticLongMethod(clientClass(env_), m, (jint) keyLengthBits);
    checkException(env_);
    return toHandle(handle);
}

void AndroidDRMClient::destroyRSAHandler(void* handler) {
    jmethodID m = staticMethod(env_, "destroyRsaKey", "(J)V");
    env_->CallStaticVoidMethod(clientClass(env_), m, fromHandle(handler));
    checkException(env_);
}

void AndroidDRMClient::extractRSAPublicKey(void* handler, unsigned char** keyOut, unsigned int* keyOutLength) {
    jmethodID m = staticMethod(env_, "rsaPublicModulus", "(J)[B");
    auto result = (jbyteArray) env_->CallStaticObjectMethod(clientClass(env_), m, fromHandle(handler));
    checkException(env_);
    std::vector<unsigned char> bytes = fromJByteArray(env_, result);
    auto* buf = (unsigned char*) malloc(bytes.size());
    memcpy(buf, bytes.data(), bytes.size());
    *keyOut = buf;
    *keyOutLength = (unsigned int) bytes.size();
}

void AndroidDRMClient::extractRSAPrivateKey(void* handler, unsigned char** keyOut, unsigned int* keyOutLength) {
    jmethodID m = staticMethod(env_, "rsaPrivateExponent", "(J)[B");
    auto result = (jbyteArray) env_->CallStaticObjectMethod(clientClass(env_), m, fromHandle(handler));
    checkException(env_);
    std::vector<unsigned char> bytes = fromJByteArray(env_, result);
    auto* buf = (unsigned char*) malloc(bytes.size());
    memcpy(buf, bytes.data(), bytes.size());
    *keyOut = buf;
    *keyOutLength = (unsigned int) bytes.size();
}

void AndroidDRMClient::extractCertificate(const unsigned char* RSAKey, unsigned int RSAKeyLength,
                                           const RSA_KEY_TYPE keyType, const std::string& password,
                                           unsigned char** certOut, unsigned int* certOutLength) {
    if (keyType != RSA_KEY_PKCS12)
        EXCEPTION(gourou::CLIENT_BAD_PARAM, "extractCertificate: unsupported key type " << keyType);
    jmethodID m = staticMethod(env_, "pkcs12Certificate", "([BLjava/lang/String;)[B");
    auto result = (jbyteArray) env_->CallStaticObjectMethod(
        clientClass(env_), m, toJByteArray(env_, RSAKey, RSAKeyLength), toJString(env_, password));
    checkException(env_);
    std::vector<unsigned char> bytes = fromJByteArray(env_, result);
    auto* buf = (unsigned char*) malloc(bytes.size());
    memcpy(buf, bytes.data(), bytes.size());
    *certOut = buf;
    *certOutLength = (unsigned int) bytes.size();
}

namespace {
jbyteArray aesCall(JNIEnv* env, const char* name, const unsigned char* key, unsigned int keyLength,
                    const unsigned char* iv, unsigned int ivLength, const unsigned char* dataIn,
                    unsigned int dataInLength) {
    jmethodID m = staticMethod(env, name, "([B[B[B)[B");
    auto result = (jbyteArray) env->CallStaticObjectMethod(
        clientClass(env), m, toJByteArray(env, key, keyLength), toJByteArray(env, iv, ivLength),
        toJByteArray(env, dataIn, dataInLength));
    checkException(env);
    return result;
}
} // namespace

void AndroidDRMClient::encrypt(CRYPTO_ALGO algo, CHAINING_MODE chaining,
                                const unsigned char* key, unsigned int keyLength,
                                const unsigned char* iv, unsigned int ivLength,
                                const unsigned char* dataIn, unsigned int dataInLength,
                                unsigned char* dataOut, unsigned int* dataOutLength) {
    if (algo != ALGO_AES || chaining != CHAIN_CBC)
        EXCEPTION(gourou::CLIENT_BAD_CHAINING, "encrypt: only AES-CBC is implemented");
    jbyteArray result = aesCall(env_, "aesCbcEncrypt", key, keyLength, iv, ivLength, dataIn, dataInLength);
    std::vector<unsigned char> bytes = fromJByteArray(env_, result);
    memcpy(dataOut, bytes.data(), bytes.size());
    *dataOutLength = (unsigned int) bytes.size();
}

void AndroidDRMClient::decrypt(CRYPTO_ALGO algo, CHAINING_MODE chaining,
                                const unsigned char* key, unsigned int keyLength,
                                const unsigned char* iv, unsigned int ivLength,
                                const unsigned char* dataIn, unsigned int dataInLength,
                                unsigned char* dataOut, unsigned int* dataOutLength) {
    if (algo == ALGO_RC4) {
        jmethodID m = staticMethod(env_, "rc4", "([B[B)[B");
        auto result = (jbyteArray) env_->CallStaticObjectMethod(
            clientClass(env_), m, toJByteArray(env_, key, keyLength), toJByteArray(env_, dataIn, dataInLength));
        checkException(env_);
        std::vector<unsigned char> bytes = fromJByteArray(env_, result);
        memcpy(dataOut, bytes.data(), bytes.size());
        *dataOutLength = (unsigned int) bytes.size();
        return;
    }
    if (chaining != CHAIN_CBC)
        EXCEPTION(gourou::CLIENT_BAD_CHAINING, "decrypt: only AES-CBC and RC4 are implemented");
    jbyteArray result = aesCall(env_, "aesCbcDecrypt", key, keyLength, iv, ivLength, dataIn, dataInLength);
    std::vector<unsigned char> bytes = fromJByteArray(env_, result);
    memcpy(dataOut, bytes.data(), bytes.size());
    *dataOutLength = (unsigned int) bytes.size();
}

// The incremental encrypt/decrypt API is declared by DRMProcessorClient but never called by
// libgourou's own fulfill()/download() path (only the one-shot encrypt()/decrypt() above are).
// Not reachable from this app's refuse-if-protected flow; implemented minimally for completeness.
void* AndroidDRMClient::encryptInit(CRYPTO_ALGO, CHAINING_MODE, const unsigned char*, unsigned int,
                                     const unsigned char*, unsigned int) {
    EXCEPTION(gourou::CLIENT_GENERIC_EXCEPTION, "encryptInit: not implemented");
}
void AndroidDRMClient::encryptUpdate(void*, const unsigned char*, unsigned int, unsigned char*, unsigned int*) {
    EXCEPTION(gourou::CLIENT_GENERIC_EXCEPTION, "encryptUpdate: not implemented");
}
void AndroidDRMClient::encryptFinalize(void*, unsigned char*, unsigned int*) {
    EXCEPTION(gourou::CLIENT_GENERIC_EXCEPTION, "encryptFinalize: not implemented");
}
void* AndroidDRMClient::decryptInit(CRYPTO_ALGO, CHAINING_MODE, const unsigned char*, unsigned int,
                                     const unsigned char*, unsigned int) {
    EXCEPTION(gourou::CLIENT_GENERIC_EXCEPTION, "decryptInit: not implemented");
}
void AndroidDRMClient::decryptUpdate(void*, const unsigned char*, unsigned int, unsigned char*, unsigned int*) {
    EXCEPTION(gourou::CLIENT_GENERIC_EXCEPTION, "decryptUpdate: not implemented");
}
void AndroidDRMClient::decryptFinalize(void*, unsigned char*, unsigned int*) {
    EXCEPTION(gourou::CLIENT_GENERIC_EXCEPTION, "decryptFinalize: not implemented");
}

void* AndroidDRMClient::zipOpen(const std::string& path) {
    jmethodID m = staticMethod(env_, "zipOpen", "(Ljava/lang/String;)J");
    jlong handle = env_->CallStaticLongMethod(clientClass(env_), m, toJString(env_, path));
    checkException(env_);
    return toHandle(handle);
}

void AndroidDRMClient::zipReadFile(void* handler, const std::string& path, gourou::ByteArray& result,
                                    bool decompress) {
    jmethodID m = staticMethod(env_, "zipReadFile", "(JLjava/lang/String;Z)[B");
    auto jresult = (jbyteArray) env_->CallStaticObjectMethod(
        clientClass(env_), m, fromHandle(handler), toJString(env_, path), (jboolean) decompress);
    checkException(env_);
    std::vector<unsigned char> bytes = fromJByteArray(env_, jresult);
    result = gourou::ByteArray(bytes.data(), (unsigned int) bytes.size());
}

void AndroidDRMClient::zipWriteFile(void* handler, const std::string& path, gourou::ByteArray& content) {
    jmethodID m = staticMethod(env_, "zipWriteFile", "(JLjava/lang/String;[B)V");
    env_->CallStaticVoidMethod(clientClass(env_), m, fromHandle(handler), toJString(env_, path),
                                toJByteArray(env_, content.data(), content.length()));
    checkException(env_);
}

void AndroidDRMClient::zipDeleteFile(void* handler, const std::string& path) {
    jmethodID m = staticMethod(env_, "zipDeleteFile", "(JLjava/lang/String;)V");
    env_->CallStaticVoidMethod(clientClass(env_), m, fromHandle(handler), toJString(env_, path));
    checkException(env_);
}

void AndroidDRMClient::zipClose(void* handler) {
    jmethodID m = staticMethod(env_, "zipClose", "(J)V");
    env_->CallStaticVoidMethod(clientClass(env_), m, fromHandle(handler));
    checkException(env_);
}

void AndroidDRMClient::inflate(gourou::ByteArray& data, gourou::ByteArray& result, int wbits) {
    if (wbits != -15) EXCEPTION(gourou::CLIENT_ZIP_ERROR, "inflate: only raw deflate (wbits=-15) is implemented");
    jmethodID m = staticMethod(env_, "rawInflate", "([B)[B");
    auto jresult = (jbyteArray) env_->CallStaticObjectMethod(
        clientClass(env_), m, toJByteArray(env_, data.data(), data.length()));
    checkException(env_);
    std::vector<unsigned char> bytes = fromJByteArray(env_, jresult);
    result = gourou::ByteArray(bytes.data(), (unsigned int) bytes.size());
}

void AndroidDRMClient::deflate(gourou::ByteArray& data, gourou::ByteArray& result, int wbits, int) {
    if (wbits != -15) EXCEPTION(gourou::CLIENT_ZIP_ERROR, "deflate: only raw deflate (wbits=-15) is implemented");
    jmethodID m = staticMethod(env_, "rawDeflate", "([B)[B");
    auto jresult = (jbyteArray) env_->CallStaticObjectMethod(
        clientClass(env_), m, toJByteArray(env_, data.data(), data.length()));
    checkException(env_);
    std::vector<unsigned char> bytes = fromJByteArray(env_, jresult);
    result = gourou::ByteArray(bytes.data(), (unsigned int) bytes.size());
}
