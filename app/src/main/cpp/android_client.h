#ifndef BOOKEND_ANDROID_CLIENT_H
#define BOOKEND_ANDROID_CLIENT_H

#include <jni.h>
#include <drmprocessorclient.h>

// Implements libgourou's DRMProcessorClient by calling back into
// com.osadalakmal.bookend.acsm.AdeptClient (see AdeptClient.kt, in :shared), which does the
// actual digest/random/HTTP/RSA/AES/zip work with plain-JVM javax.crypto, java.security,
// OkHttp and java.util.zip. No OpenSSL, libcurl or zlib is vendored. This file has nothing
// Android-specific in it (despite the name) and is compiled as-is for the desktop build too
// (see desktop/build.gradle.kts), just against a different JNI toolchain.
class AndroidDRMClient : public gourou::DRMProcessorClient {
public:
    // Must be called before any libgourou call made on this thread, and cleared after.
    void setEnv(JNIEnv* env) { env_ = env; }

    void* createDigest(const std::string& digestName) override;
    void digestUpdate(void* handler, unsigned char* data, unsigned int length) override;
    void digestFinalize(void* handler, unsigned char* digestOut) override;
    void digest(const std::string& digestName, unsigned char* data, unsigned int length,
                unsigned char* digestOut) override;

    void randBytes(unsigned char* bytesOut, unsigned int length) override;

    std::string sendHTTPRequest(const std::string& URL, const std::string& POSTData,
                                 const std::string& contentType,
                                 std::map<std::string, std::string>* responseHeaders,
                                 int fd, bool resume) override;

    void RSAPrivateEncrypt(const unsigned char* RSAKey, unsigned int RSAKeyLength,
                            const RSA_KEY_TYPE keyType, const std::string& password,
                            const unsigned char* data, unsigned dataLength,
                            unsigned char* res) override;
    void RSAPrivateDecrypt(const unsigned char* RSAKey, unsigned int RSAKeyLength,
                            const RSA_KEY_TYPE keyType, const std::string& password,
                            const unsigned char* data, unsigned dataLength,
                            unsigned char* res) override;
    void RSAPublicEncrypt(const unsigned char* RSAKey, unsigned int RSAKeyLength,
                           const RSA_KEY_TYPE keyType,
                           const unsigned char* data, unsigned dataLength,
                           unsigned char* res) override;
    void* generateRSAKey(int keyLengthBits) override;
    void destroyRSAHandler(void* handler) override;
    void extractRSAPublicKey(void* handler, unsigned char** keyOut, unsigned int* keyOutLength) override;
    void extractRSAPrivateKey(void* handler, unsigned char** keyOut, unsigned int* keyOutLength) override;
    void extractCertificate(const unsigned char* RSAKey, unsigned int RSAKeyLength,
                             const RSA_KEY_TYPE keyType, const std::string& password,
                             unsigned char** certOut, unsigned int* certOutLength) override;

    void encrypt(CRYPTO_ALGO algo, CHAINING_MODE chaining,
                 const unsigned char* key, unsigned int keyLength,
                 const unsigned char* iv, unsigned int ivLength,
                 const unsigned char* dataIn, unsigned int dataInLength,
                 unsigned char* dataOut, unsigned int* dataOutLength) override;
    void* encryptInit(CRYPTO_ALGO algo, CHAINING_MODE chaining,
                       const unsigned char* key, unsigned int keyLength,
                       const unsigned char* iv, unsigned int ivLength) override;
    void encryptUpdate(void* handler, const unsigned char* dataIn, unsigned int dataInLength,
                        unsigned char* dataOut, unsigned int* dataOutLength) override;
    void encryptFinalize(void* handler, unsigned char* dataOut, unsigned int* dataOutLength) override;
    void decrypt(CRYPTO_ALGO algo, CHAINING_MODE chaining,
                 const unsigned char* key, unsigned int keyLength,
                 const unsigned char* iv, unsigned int ivLength,
                 const unsigned char* dataIn, unsigned int dataInLength,
                 unsigned char* dataOut, unsigned int* dataOutLength) override;
    void* decryptInit(CRYPTO_ALGO algo, CHAINING_MODE chaining,
                       const unsigned char* key, unsigned int keyLength,
                       const unsigned char* iv, unsigned int ivLength) override;
    void decryptUpdate(void* handler, const unsigned char* dataIn, unsigned int dataInLength,
                        unsigned char* dataOut, unsigned int* dataOutLength) override;
    void decryptFinalize(void* handler, unsigned char* dataOut, unsigned int* dataOutLength) override;

    void* zipOpen(const std::string& path) override;
    void zipReadFile(void* handler, const std::string& path, gourou::ByteArray& result,
                      bool decompress) override;
    void zipWriteFile(void* handler, const std::string& path, gourou::ByteArray& content) override;
    void zipDeleteFile(void* handler, const std::string& path) override;
    void zipClose(void* handler) override;
    void inflate(gourou::ByteArray& data, gourou::ByteArray& result, int wbits) override;
    void deflate(gourou::ByteArray& data, gourou::ByteArray& result, int wbits,
                 int compressionLevel) override;

private:
    JNIEnv* env_ = nullptr;
};

#endif
