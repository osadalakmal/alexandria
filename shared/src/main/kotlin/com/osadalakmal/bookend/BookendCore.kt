package com.osadalakmal.bookend

import com.osadalakmal.bookend.acsm.AcsmException
import com.osadalakmal.bookend.acsm.AcsmFulfiller
import com.osadalakmal.bookend.transfer.LocalSendClient
import com.osadalakmal.bookend.transfer.LocalSendDevice
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import java.io.File

data class UiState(
    val devices: List<LocalSendDevice> = emptyList(),
    val selected: LocalSendDevice? = null,
    val scanning: Boolean = false,
    val busy: Boolean = false,
    val needsAdobeSignIn: Boolean = false,
    val status: String = "Open an ACSM file, or pick an EPUB to test the transfer.",
)

/**
 * Orchestrates ACSM fulfilment and LocalSend transfer. Independent of any UI toolkit and
 * of how the host obtains files (Android's content:// Uris vs. plain desktop file paths),
 * so Android and desktop share this instead of duplicating the flow. [scope] should be
 * cancelled when the host (Activity, window, ...) is destroyed. [onDeviceSelected] persists
 * the chosen Kobo however the platform prefers (SharedPreferences, java.util.prefs, ...).
 */
class BookendCore(
    private val scope: CoroutineScope,
    private val fulfiller: AcsmFulfiller,
    savedDevice: LocalSendDevice?,
    private val onDeviceSelected: (LocalSendDevice) -> Unit,
    private val client: LocalSendClient = LocalSendClient(),
) {
    private val _state = MutableStateFlow(UiState(selected = savedDevice))
    val state: StateFlow<UiState> = _state.asStateFlow()

    fun signInToAdobe(adobeId: String, password: String) = run {
        fulfiller.activate(adobeId, password)
        _state.update { it.copy(needsAdobeSignIn = false) }
        setStatus("Signed in. Open the ACSM file again.")
    }

    /** [localIpv4] is this device's own address on the Wi-Fi it shares with the Kobo, if any. */
    fun scan(localIpv4: String?) {
        if (localIpv4 == null) return setStatus("Connect to Wi-Fi first.")
        _state.update { it.copy(scanning = true, status = "Looking for the Kobo…") }
        scope.launch {
            val found = client.scan(localIpv4)
            _state.update {
                it.copy(
                    scanning = false,
                    devices = found,
                    selected = it.selected ?: found.singleOrNull()?.also(onDeviceSelected),
                    status = if (found.isEmpty()) "No LocalSend receiver found. Start it in KOReader."
                    else "Found ${found.size} device(s).",
                )
            }
        }
    }

    fun select(device: LocalSendDevice) {
        onDeviceSelected(device)
        _state.update { it.copy(selected = device) }
    }

    /** ACSM -> download -> send. [acsm] obtains the ticket file, e.g. by copying a content Uri. */
    fun handleAcsm(cacheDir: File, acsm: suspend () -> File) = run { send(fulfiller.fulfil(acsm(), cacheDir)) }

    /** Test path: send an existing EPUB or PDF without the ACSM step. */
    fun handleBook(book: suspend () -> File) = run { send(book()) }

    private suspend fun send(book: File) {
        val device = _state.value.selected ?: error("Pick the Kobo first.")
        setStatus("Sending ${book.name}…")
        val mime = if (book.extension.equals("pdf", true)) "application/pdf" else "application/epub+zip"
        client.send(device, book, mime)
        setStatus("Sent ${book.name} to ${device.alias}.")
    }

    private fun run(block: suspend () -> Unit) {
        _state.update { it.copy(busy = true) }
        scope.launch {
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
}
