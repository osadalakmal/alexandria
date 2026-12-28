package com.osadalakmal.bookend.acsm

import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.math.BigInteger
import java.security.KeyPairGenerator
import java.security.KeyStore
import java.security.MessageDigest
import java.security.SecureRandom
import java.security.cert.CertificateFactory
import java.security.interfaces.RSAPrivateKey
import java.security.interfaces.RSAPublicKey
import java.security.spec.RSAKeyGenParameterSpec
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.atomic.AtomicLong
import java.util.zip.CRC32
import java.util.zip.Deflater
import java.util.zip.Inflater
import java.util.zip.ZipEntry
import java.util.zip.ZipFile
import java.util.zip.ZipOutputStream
import javax.crypto.Cipher
import javax.crypto.spec.IvParameterSpec
import javax.crypto.spec.SecretKeySpec
import okhttp3.MediaType.Companion.toMediaTypeOrNull
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody.Companion.toRequestBody
import java.io.FileOutputStream
import java.util.concurrent.TimeUnit

/**
 * Implements the platform-specific half of libgourou's DRMProcessorClient (see
 * android_client.cpp, which calls these methods via JNI): digest, random, HTTP, RSA, AES
 * and zip primitives, using Android's own crypto and java.util.zip instead of vendoring
 * OpenSSL, libcurl or zlib. All methods are called from the native side on whichever
 * thread made the original NativeAdept call; there is no concurrent use in this app.
 */
object AdeptClient {
    private val http = OkHttpClient.Builder()
        .connectTimeout(20, TimeUnit.SECONDS)
        .readTimeout(60, TimeUnit.SECONDS)
        .writeTimeout(60, TimeUnit.SECONDS)
        .build()

    private val nextHandle = AtomicLong(1)
    private val digests = ConcurrentHashMap<Long, MessageDigest>()
    private val rsaKeys = ConcurrentHashMap<Long, java.security.KeyPair>()
    private val zips = ConcurrentHashMap<Long, ZipModel>()

    @Volatile
    private var lastContentType: String? = null

    private fun digestAlgo(name: String) = MessageDigest.getInstance(name)

    @JvmStatic
    fun createDigest(name: String): Long {
        val handle = nextHandle.getAndIncrement()
        digests[handle] = digestAlgo(name)
        return handle
    }

    @JvmStatic
    fun digestUpdate(handle: Long, data: ByteArray) {
        digests.getValue(handle).update(data)
    }

    @JvmStatic
    fun digestFinalize(handle: Long): ByteArray = digests.remove(handle)!!.digest()

    @JvmStatic
    fun digest(name: String, data: ByteArray): ByteArray = digestAlgo(name).digest(data)

    @JvmStatic
    fun randomBytes(length: Int): ByteArray = ByteArray(length).also { SecureRandom().nextBytes(it) }

    /** Performs the request; if [fd] is non-zero, streams the body there and returns an empty array. */
    @JvmStatic
    fun httpRequest(url: String, postData: ByteArray?, contentType: String?, fd: Int, resume: Boolean): ByteArray {
        val builder = Request.Builder().url(url)
        if (postData != null) {
            builder.post(postData.toRequestBody((contentType ?: "application/octet-stream").toMediaTypeOrNull()))
        }
        http.newCall(builder.build()).execute().use { response ->
            if (!response.isSuccessful) throw java.io.IOException("HTTP ${response.code} for $url")
            lastContentType = response.header("Content-Type")
            val body = response.body ?: return ByteArray(0)
            if (fd == 0) return body.bytes()
            // fd was opened (and lseek'd, if resuming) by the native side; dup it rather than
            // taking ownership, since libgourou closes its own fd itself after this returns.
            android.os.ParcelFileDescriptor.fromFd(fd).use { pfd ->
                android.os.ParcelFileDescriptor.AutoCloseOutputStream(pfd).use { out ->
                    body.byteStream().copyTo(out)
                }
            }
            return ByteArray(0)
        }
    }

    @JvmStatic
    fun lastContentType(): String? = lastContentType

    private fun pkcs12PrivateKey(pkcs12: ByteArray, password: String): java.security.PrivateKey {
        val ks = KeyStore.getInstance("PKCS12")
        ks.load(ByteArrayInputStream(pkcs12), password.toCharArray())
        val alias = ks.aliases().nextElement()
        return ks.getKey(alias, password.toCharArray()) as java.security.PrivateKey
    }

    @JvmStatic
    fun rsaPrivateEncryptPkcs12(pkcs12: ByteArray, password: String, data: ByteArray): ByteArray {
        val cipher = Cipher.getInstance("RSA/ECB/PKCS1Padding")
        cipher.init(Cipher.ENCRYPT_MODE, pkcs12PrivateKey(pkcs12, password))
        return cipher.doFinal(data)
    }

    @JvmStatic
    fun rsaPrivateDecryptPkcs12(pkcs12: ByteArray, password: String, data: ByteArray): ByteArray {
        val cipher = Cipher.getInstance("RSA/ECB/PKCS1Padding")
        cipher.init(Cipher.DECRYPT_MODE, pkcs12PrivateKey(pkcs12, password))
        return cipher.doFinal(data)
    }

    @JvmStatic
    fun rsaPublicEncryptX509(cert: ByteArray, data: ByteArray): ByteArray {
        val certificate = CertificateFactory.getInstance("X.509").generateCertificate(ByteArrayInputStream(cert))
        val cipher = Cipher.getInstance("RSA/ECB/PKCS1Padding")
        cipher.init(Cipher.ENCRYPT_MODE, certificate.publicKey)
        return cipher.doFinal(data)
    }

    @JvmStatic
    fun pkcs12Certificate(pkcs12: ByteArray, password: String): ByteArray {
        val ks = KeyStore.getInstance("PKCS12")
        ks.load(ByteArrayInputStream(pkcs12), password.toCharArray())
        val alias = ks.aliases().nextElement()
        return ks.getCertificate(alias).encoded
    }

    @JvmStatic
    fun generateRsaKey(bits: Int): Long {
        val kpg = KeyPairGenerator.getInstance("RSA")
        kpg.initialize(RSAKeyGenParameterSpec(bits, RSAKeyGenParameterSpec.F4))
        val handle = nextHandle.getAndIncrement()
        rsaKeys[handle] = kpg.generateKeyPair()
        return handle
    }

    @JvmStatic
    fun destroyRsaKey(handle: Long) {
        rsaKeys.remove(handle)
    }

    /** Big-endian bytes, fixed to the key's byte length (libgourou allocates fixed-size buffers). */
    private fun BigInteger.toFixedBytes(sizeBytes: Int): ByteArray {
        val raw = toByteArray()
        val trimmed = if (raw.size > sizeBytes) raw.copyOfRange(raw.size - sizeBytes, raw.size) else raw
        if (trimmed.size == sizeBytes) return trimmed
        val padded = ByteArray(sizeBytes)
        System.arraycopy(trimmed, 0, padded, sizeBytes - trimmed.size, trimmed.size)
        return padded
    }

    @JvmStatic
    fun rsaPublicModulus(handle: Long): ByteArray {
        val pub = rsaKeys.getValue(handle).public as RSAPublicKey
        val sizeBytes = (pub.modulus.bitLength() + 7) / 8
        return pub.modulus.toFixedBytes(sizeBytes)
    }

    @JvmStatic
    fun rsaPrivateExponent(handle: Long): ByteArray {
        val pair = rsaKeys.getValue(handle)
        val priv = pair.private as RSAPrivateKey
        val sizeBytes = (priv.modulus.bitLength() + 7) / 8
        return priv.privateExponent.toFixedBytes(sizeBytes)
    }

    @JvmStatic
    fun aesCbcEncrypt(key: ByteArray, iv: ByteArray, data: ByteArray): ByteArray {
        val cipher = Cipher.getInstance("AES/CBC/PKCS5Padding")
        cipher.init(Cipher.ENCRYPT_MODE, SecretKeySpec(key, "AES"), IvParameterSpec(iv))
        return cipher.doFinal(data)
    }

    @JvmStatic
    fun aesCbcDecrypt(key: ByteArray, iv: ByteArray, data: ByteArray): ByteArray {
        val cipher = Cipher.getInstance("AES/CBC/PKCS5Padding")
        cipher.init(Cipher.DECRYPT_MODE, SecretKeySpec(key, "AES"), IvParameterSpec(iv))
        return cipher.doFinal(data)
    }

    /** Plain RC4 (KSA+PRGA). Only reachable through removeDRM(), which this app never calls. */
    @JvmStatic
    fun rc4(key: ByteArray, data: ByteArray): ByteArray {
        val s = IntArray(256) { it }
        var j = 0
        for (i in 0 until 256) {
            j = (j + s[i] + (key[i % key.size].toInt() and 0xFF)) and 0xFF
            val tmp = s[i]; s[i] = s[j]; s[j] = tmp
        }
        val out = ByteArray(data.size)
        var i = 0
        j = 0
        for (n in data.indices) {
            i = (i + 1) and 0xFF
            j = (j + s[i]) and 0xFF
            val tmp = s[i]; s[i] = s[j]; s[j] = tmp
            val k = s[(s[i] + s[j]) and 0xFF]
            out[n] = (data[n].toInt() xor k).toByte()
        }
        return out
    }

    private class ZipModel(val sourcePath: String) {
        // Order matters for OCF-valid EPUBs (mimetype first, stored); LinkedHashMap preserves it.
        val entries = LinkedHashMap<String, Pair<ByteArray, Int>>()

        init {
            ZipFile(sourcePath).use { zip ->
                val en = zip.entries()
                while (en.hasMoreElements()) {
                    val entry = en.nextElement()
                    val content = zip.getInputStream(entry).use { it.readBytes() }
                    entries[entry.name] = content to entry.method
                }
            }
        }

        fun writeBack() {
            ZipOutputStream(FileOutputStream(sourcePath)).use { zos ->
                for ((name, pair) in entries) {
                    val (content, method) = pair
                    val entry = ZipEntry(name)
                    if (method == ZipEntry.STORED) {
                        entry.method = ZipEntry.STORED
                        entry.size = content.size.toLong()
                        entry.crc = CRC32().apply { update(content) }.value
                    } else {
                        entry.method = ZipEntry.DEFLATED
                    }
                    zos.putNextEntry(entry)
                    zos.write(content)
                    zos.closeEntry()
                }
            }
        }
    }

    @JvmStatic
    fun zipOpen(path: String): Long {
        val handle = nextHandle.getAndIncrement()
        zips[handle] = ZipModel(path)
        return handle
    }

    @JvmStatic
    fun zipReadFile(handle: Long, path: String, decompress: Boolean): ByteArray =
        zips.getValue(handle).entries[path]?.first
            ?: throw java.io.IOException("No such zip entry: $path")

    @JvmStatic
    fun zipWriteFile(handle: Long, path: String, content: ByteArray) {
        val model = zips.getValue(handle)
        val method = model.entries[path]?.second ?: ZipEntry.DEFLATED
        model.entries[path] = content to method
    }

    @JvmStatic
    fun zipDeleteFile(handle: Long, path: String) {
        zips.getValue(handle).entries.remove(path)
    }

    @JvmStatic
    fun zipClose(handle: Long) {
        zips.remove(handle)!!.writeBack()
    }

    @JvmStatic
    fun rawInflate(data: ByteArray): ByteArray {
        val inflater = Inflater(true)
        inflater.setInput(data)
        val out = ByteArrayOutputStream(data.size * 3)
        val buf = ByteArray(8192)
        while (!inflater.finished()) {
            val n = inflater.inflate(buf)
            if (n == 0 && inflater.needsInput()) break
            out.write(buf, 0, n)
        }
        inflater.end()
        return out.toByteArray()
    }

    @JvmStatic
    fun rawDeflate(data: ByteArray): ByteArray {
        val deflater = Deflater(Deflater.DEFAULT_COMPRESSION, true)
        deflater.setInput(data)
        deflater.finish()
        val out = ByteArrayOutputStream(data.size)
        val buf = ByteArray(8192)
        while (!deflater.finished()) {
            val n = deflater.deflate(buf)
            out.write(buf, 0, n)
        }
        deflater.end()
        return out.toByteArray()
    }
}
