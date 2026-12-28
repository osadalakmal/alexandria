package com.osadalakmal.bookend.acsm

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.security.SecureRandom
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

/**
 * Exercises the pure-JVM half of AdeptClient (digest/AES/RSA/RC4/deflate/zip): everything
 * except httpRequest, which needs a real network call. These don't need the native
 * libbookend_adept.so, so they run as ordinary JVM unit tests.
 */
class AdeptClientTest {
    @Test
    fun sha1MatchesKnownVector() {
        val digest = AdeptClient.digest("SHA1", "abc".toByteArray())
        assertEquals(
            "a9993e364706816aba3e25717850c26c9cd0d89d",
            digest.joinToString("") { "%02x".format(it.toInt() and 0xFF) },
        )
    }

    @Test
    fun incrementalDigestMatchesOneShot() {
        val handle = AdeptClient.createDigest("SHA1")
        AdeptClient.digestUpdate(handle, "ab".toByteArray())
        AdeptClient.digestUpdate(handle, "c".toByteArray())
        val incremental = AdeptClient.digestFinalize(handle)
        assertArrayEquals(AdeptClient.digest("SHA1", "abc".toByteArray()), incremental)
    }

    @Test
    fun aesCbcRoundTrips() {
        val key = ByteArray(16).also { SecureRandom().nextBytes(it) }
        val iv = ByteArray(16).also { SecureRandom().nextBytes(it) }
        val plaintext = "the quick brown fox".toByteArray()
        val encrypted = AdeptClient.aesCbcEncrypt(key, iv, plaintext)
        assertArrayEquals(plaintext, AdeptClient.aesCbcDecrypt(key, iv, encrypted))
    }

    @Test
    fun rc4RoundTrips() {
        val key = "device-key-bytes".toByteArray()
        val plaintext = "jumps over the lazy dog".toByteArray()
        val encrypted = AdeptClient.rc4(key, plaintext)
        assertArrayEquals(plaintext, AdeptClient.rc4(key, encrypted))
    }

    @Test
    fun rawDeflateInflateRoundTrips() {
        val data = "a".repeat(500).toByteArray()
        val deflated = AdeptClient.rawDeflate(data)
        assertTrue(deflated.size < data.size)
        assertArrayEquals(data, AdeptClient.rawInflate(deflated))
    }

    @Test
    fun rsaKeyRoundTrips() {
        val handle = AdeptClient.generateRsaKey(1024)
        val modulus = AdeptClient.rsaPublicModulus(handle)
        val privateExponent = AdeptClient.rsaPrivateExponent(handle)
        assertEquals(128, modulus.size)
        assertEquals(128, privateExponent.size)
        AdeptClient.destroyRsaKey(handle)
    }

    @Test
    fun zipWriteThenReadRoundTrips() {
        val file = File.createTempFile("bookend-test", ".zip")
        try {
            ZipOutputStream(file.outputStream()).use { zos ->
                zos.putNextEntry(ZipEntry("mimetype"))
                zos.write("application/epub+zip".toByteArray())
                zos.closeEntry()
            }

            val handle = AdeptClient.zipOpen(file.path)
            AdeptClient.zipWriteFile(handle, "META-INF/rights.xml", "<rights/>".toByteArray())
            AdeptClient.zipClose(handle)

            val reopened = AdeptClient.zipOpen(file.path)
            assertArrayEquals(
                "application/epub+zip".toByteArray(),
                AdeptClient.zipReadFile(reopened, "mimetype", true),
            )
            assertArrayEquals(
                "<rights/>".toByteArray(),
                AdeptClient.zipReadFile(reopened, "META-INF/rights.xml", true),
            )
            AdeptClient.zipClose(reopened)
        } finally {
            file.delete()
        }
    }
}
