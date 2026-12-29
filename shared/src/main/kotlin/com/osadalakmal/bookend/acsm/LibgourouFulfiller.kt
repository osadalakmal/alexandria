package com.osadalakmal.bookend.acsm

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File
import java.util.zip.ZipFile

/**
 * Fulfils ACSM tickets via libbookend_adept.so (libgourou, LGPLv3 — see
 * app/src/main/cpp/third_party/libgourou). EPUB only: PDF tickets are refused by the
 * native side. Device activation is anonymous unless [activate] is called with a real
 * Adobe ID first (some distributors require one; many don't).
 *
 * [adeptDir] holds device.xml, devicesalt and activation.xml; it is created if missing.
 * Each platform picks its own app-private location (Android's filesDir, or a dotfile
 * under the user's home directory on desktop).
 */
class LibgourouFulfiller(dir: File) : AcsmFulfiller {
    private val adeptDir = dir.apply { mkdirs() }
    private val handle: Long by lazy { NativeAdept.createProcessor(adeptDir.path) }

    override val isActivated: Boolean
        get() = NativeAdept.isActivated(handle)

    override suspend fun activate(adobeId: String, password: String) = withContext(Dispatchers.IO) {
        try {
            NativeAdept.signIn(handle, adobeId, password)
            NativeAdept.activateDevice(handle)
        } catch (e: AdeptNativeException) {
            throw AcsmException.Failed(e.message ?: "activation failed")
        }
    }

    override suspend fun fulfil(acsm: File, outputDir: File): File = withContext(Dispatchers.IO) {
        if (!isActivated) throw AcsmException.NotActivated()

        val out = File(outputDir, "fulfilled-${System.currentTimeMillis()}.epub")
        try {
            NativeAdept.fulfillAndDownload(handle, acsm.path, out.path)
        } catch (e: AdeptNativeException) {
            out.delete()
            throw AcsmException.Failed(e.message ?: "download failed")
        }

        if (isProtected(out)) {
            out.delete()
            throw AcsmException.Protected()
        }
        out
    }

    /** True if the downloaded EPUB actually encrypts any resource (vs. just carrying a rights.xml). */
    private fun isProtected(epub: File): Boolean = try {
        ZipFile(epub).use { zip ->
            val entry = zip.getEntry("META-INF/encryption.xml") ?: return false
            val xml = zip.getInputStream(entry).use { it.readBytes() }.toString(Charsets.UTF_8)
            xml.contains("CipherReference")
        }
    } catch (_: Exception) {
        true // Can't confirm it's safe, so don't send it.
    }
}
