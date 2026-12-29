package com.osadalakmal.bookend.desktop

import com.osadalakmal.bookend.BookendCore
import com.osadalakmal.bookend.UiState
import com.osadalakmal.bookend.acsm.LibgourouFulfiller
import com.osadalakmal.bookend.transfer.LocalSendClient
import com.osadalakmal.bookend.transfer.LocalSendDevice
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.StateFlow
import java.io.File
import java.net.Inet4Address
import java.net.NetworkInterface
import java.util.prefs.Preferences
import kotlinx.coroutines.Dispatchers

/** Desktop counterpart of the Android app's BookendViewModel; same BookendCore underneath. */
class DesktopBookendViewModel {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private val prefs = Preferences.userRoot().node("com/osadalakmal/bookend")
    private val cacheDir = File(System.getProperty("java.io.tmpdir"), "bookend").apply { mkdirs() }
    private val adeptDir = File(System.getProperty("user.home"), ".bookend/adept")

    private val core = BookendCore(
        scope = scope,
        fulfiller = LibgourouFulfiller(adeptDir),
        savedDevice = loadSavedDevice(),
        onDeviceSelected = ::saveDevice,
        client = LocalSendClient(ownDeviceModel = "Linux", ownDeviceType = "desktop"),
    )
    val state: StateFlow<UiState> = core.state

    fun signInToAdobe(adobeId: String, password: String) = core.signInToAdobe(adobeId, password)

    fun scan() = core.scan(localIpv4())

    fun select(device: LocalSendDevice) = core.select(device)

    /** ACSM -> download -> send. [acsm] is the ticket file the user picked. */
    fun handleAcsm(acsm: File) = core.handleAcsm(cacheDir) { acsm }

    /** Test path: send an existing EPUB or PDF without the ACSM step. */
    fun handleBook(book: File) = core.handleBook { book }

    fun close() = scope.cancel()

    private fun localIpv4(): String? =
        NetworkInterface.getNetworkInterfaces().asSequence()
            .filter { it.isUp && !it.isLoopback }
            .flatMap { it.inetAddresses.asSequence() }
            .filterIsInstance<Inet4Address>()
            .firstOrNull()?.hostAddress

    private fun saveDevice(d: LocalSendDevice) {
        prefs.put("alias", d.alias)
        prefs.put("host", d.host)
        prefs.putInt("port", d.port)
    }

    private fun loadSavedDevice(): LocalSendDevice? {
        val host = prefs.get("host", null) ?: return null
        return LocalSendDevice(prefs.get("alias", host), host, prefs.getInt("port", LocalSendClient.PORT))
    }
}
