package com.osadalakmal.bookend.acsm

/** Thrown by the native side for any libgourou (ADEPT protocol) error. */
class AdeptNativeException(message: String) : Exception(message)

/**
 * JNI entry points into libbookend_adept.so (see app/src/main/cpp). The native side calls
 * back into [AdeptClient] for everything platform-specific (crypto, HTTP, zip).
 */
object NativeAdept {
    init {
        System.loadLibrary("bookend_adept")
    }

    /** [adeptDir] holds device.xml, devicesalt and activation.xml; created on first use. */
    external fun createProcessor(adeptDir: String): Long
    external fun destroyProcessor(handle: Long)
    external fun isActivated(handle: Long): Boolean
    external fun signIn(handle: Long, adobeId: String, password: String)
    external fun activateDevice(handle: Long)

    /** Returns the fulfilled item's resource URN. Throws [AdeptNativeException] on failure. */
    external fun fulfillAndDownload(handle: Long, acsmPath: String, outputPath: String): String
}
