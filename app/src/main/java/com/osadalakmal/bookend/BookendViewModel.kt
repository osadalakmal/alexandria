package com.osadalakmal.bookend

import android.app.Application
import android.content.Context
import android.net.ConnectivityManager
import android.net.Uri
import android.provider.OpenableColumns
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.osadalakmal.bookend.acsm.LibgourouFulfiller
import com.osadalakmal.bookend.transfer.LocalSendClient
import com.osadalakmal.bookend.transfer.LocalSendDevice
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.withContext
import java.io.File
import java.net.Inet4Address

class BookendViewModel(app: Application) : AndroidViewModel(app) {
    private val prefs = app.getSharedPreferences("bookend", Context.MODE_PRIVATE)
    private val core = BookendCore(
        scope = viewModelScope,
        fulfiller = LibgourouFulfiller(File(app.filesDir, "adept")),
        savedDevice = loadSavedDevice(),
        onDeviceSelected = ::saveDevice,
        client = LocalSendClient(ownDeviceModel = "Android", ownDeviceType = "mobile"),
    )
    val state: StateFlow<UiState> = core.state

    fun signInToAdobe(adobeId: String, password: String) = core.signInToAdobe(adobeId, password)

    fun scan() = core.scan(localIpv4())

    fun select(device: LocalSendDevice) = core.select(device)

    /** ACSM -> download -> send. */
    fun handleAcsm(uri: Uri) =
        core.handleAcsm(getApplication<Application>().cacheDir) { copyToCache(uri, "ticket.acsm") }

    /** Test path: send an existing EPUB or PDF without the ACSM step. */
    fun handleBook(uri: Uri) = core.handleBook { copyToCache(uri, displayName(uri) ?: "book.epub") }

    private suspend fun copyToCache(uri: Uri, name: String): File = withContext(Dispatchers.IO) {
        val out = File(getApplication<Application>().cacheDir, name.replace('/', '_'))
        getApplication<Application>().contentResolver.openInputStream(uri)!!.use { input ->
            out.outputStream().use { input.copyTo(it) }
        }
        out
    }

    private fun displayName(uri: Uri): String? =
        getApplication<Application>().contentResolver.query(uri, null, null, null, null)?.use { c ->
            val i = c.getColumnIndex(OpenableColumns.DISPLAY_NAME)
            if (i >= 0 && c.moveToFirst()) c.getString(i) else null
        }

    private fun localIpv4(): String? {
        val cm = getApplication<Application>().getSystemService(ConnectivityManager::class.java)
        val props = cm.getLinkProperties(cm.activeNetwork) ?: return null
        return props.linkAddresses.map { it.address }.filterIsInstance<Inet4Address>()
            .firstOrNull()?.hostAddress
    }

    private fun saveDevice(d: LocalSendDevice) =
        prefs.edit().putString("alias", d.alias).putString("host", d.host).putInt("port", d.port).apply()

    private fun loadSavedDevice(): LocalSendDevice? {
        val host = prefs.getString("host", null) ?: return null
        return LocalSendDevice(prefs.getString("alias", host)!!, host, prefs.getInt("port", LocalSendClient.PORT))
    }
}
