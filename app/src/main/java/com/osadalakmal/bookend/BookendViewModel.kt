package com.osadalakmal.bookend

import android.app.Application
import android.content.Context
import android.net.ConnectivityManager
import android.net.Uri
import android.provider.OpenableColumns
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.osadalakmal.bookend.acsm.AcsmException
import com.osadalakmal.bookend.acsm.AcsmFulfiller
import com.osadalakmal.bookend.acsm.LibgourouFulfiller
import com.osadalakmal.bookend.transfer.LocalSendClient
import com.osadalakmal.bookend.transfer.LocalSendDevice
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.net.Inet4Address

data class UiState(
    val devices: List<LocalSendDevice> = emptyList(),
    val selected: LocalSendDevice? = null,
    val scanning: Boolean = false,
    val busy: Boolean = false,
    val needsAdobeSignIn: Boolean = false,
    val status: String = "Open an ACSM file, or pick an EPUB to test the transfer.",
)

class BookendViewModel(app: Application) : AndroidViewModel(app) {
    private val prefs = app.getSharedPreferences("bookend", Context.MODE_PRIVATE)
    private val client = LocalSendClient()
    private val fulfiller: AcsmFulfiller = LibgourouFulfiller(app)

    private val _state = MutableStateFlow(UiState(selected = loadSavedDevice()))
    val state: StateFlow<UiState> = _state.asStateFlow()

    fun signInToAdobe(adobeId: String, password: String) = run {
        fulfiller.activate(adobeId, password)
        _state.update { it.copy(needsAdobeSignIn = false) }
        setStatus("Signed in. Open the ACSM file again.")
    }

    fun scan() {
        val ip = localIpv4() ?: return setStatus("Connect to Wi-Fi first.")
        _state.update { it.copy(scanning = true, status = "Looking for the Kobo…") }
        viewModelScope.launch {
            val found = client.scan(ip)
            _state.update {
                it.copy(
                    scanning = false,
                    devices = found,
                    selected = it.selected ?: found.singleOrNull()?.also(::saveDevice),
                    status = if (found.isEmpty()) "No LocalSend receiver found. Start it in KOReader."
                    else "Found ${found.size} device(s).",
                )
            }
        }
    }

    fun select(device: LocalSendDevice) {
        saveDevice(device)
        _state.update { it.copy(selected = device) }
    }

    /** ACSM -> download -> send. */
    fun handleAcsm(uri: Uri) = run {
        val acsm = copyToCache(uri, "ticket.acsm")
        val book = fulfiller.fulfil(acsm, getApplication<Application>().cacheDir)
        send(book)
    }

    /** Test path: send an existing EPUB or PDF without the ACSM step. */
    fun handleBook(uri: Uri) = run {
        send(copyToCache(uri, displayName(uri) ?: "book.epub"))
    }

    private suspend fun send(book: File) {
        val device = _state.value.selected ?: error("Pick the Kobo first.")
        setStatus("Sending ${book.name}…")
        val mime = if (book.extension.equals("pdf", true)) "application/pdf" else "application/epub+zip"
        client.send(device, book, mime)
        setStatus("Sent ${book.name} to ${device.alias}.")
    }

    private fun run(block: suspend () -> Unit) {
        _state.update { it.copy(busy = true) }
        viewModelScope.launch {
            try {
                block()
            } catch (e: AcsmException.NotActivated) {
                _state.update { it.copy(needsAdobeSignIn = true) }
                setStatus(e.message ?: "Sign in with your Adobe ID first.")
            } catch (e: AcsmException) {
                setStatus(e.message ?: "Download failed.")
            } catch (e: Throwable) {
                // Catches UnsatisfiedLinkError too: the native ACSM library is new and unverified.
                setStatus(e.message ?: "Something went wrong.")
            } finally {
                _state.update { it.copy(busy = false) }
            }
        }
    }

    private fun setStatus(text: String) = _state.update { it.copy(status = text) }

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
