package com.osadalakmal.bookend.acsm

import java.io.File

/**
 * Turns an ACSM download ticket into a book file (EPUB or PDF).
 *
 * The real implementation wraps libgourou (C++, LGPL) through JNI. See README.md for how to
 * vendor it. This app handles DRM-free books only: if the downloaded file is still protected,
 * [fulfil] must fail with [AcsmException.Protected] rather than pass the file on.
 */
interface AcsmFulfiller {
    /** One-time Adobe ID sign-in. Credentials are kept by the implementation. */
    suspend fun activate(adobeId: String, password: String)

    val isActivated: Boolean

    /** Downloads the book described by [acsm] into [outputDir] and returns the file. */
    suspend fun fulfil(acsm: File, outputDir: File): File
}

sealed class AcsmException(message: String) : Exception(message) {
    class NotActivated : AcsmException("Sign in with your Adobe ID first.")
    class Protected : AcsmException("This book is still copy-protected, so it can't be sent.")
    class Unavailable : AcsmException("ACSM downloading is not built into this version yet.")
    class Failed(detail: String) : AcsmException("Download failed: $detail")
}

/** Placeholder until libgourou is wired in. Lets the rest of the app run end to end. */
class UnavailableFulfiller : AcsmFulfiller {
    override val isActivated = false
    override suspend fun activate(adobeId: String, password: String) = throw AcsmException.Unavailable()
    override suspend fun fulfil(acsm: File, outputDir: File): File = throw AcsmException.Unavailable()
}
