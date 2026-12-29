package com.osadalakmal.bookend.transfer

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.withContext
import okhttp3.MediaType.Companion.toMediaType
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody.Companion.asRequestBody
import okhttp3.RequestBody.Companion.toRequestBody
import org.json.JSONObject
import java.io.File
import java.security.SecureRandom
import java.security.cert.X509Certificate
import java.util.UUID
import java.util.concurrent.TimeUnit
import javax.net.ssl.SSLContext
import javax.net.ssl.X509TrustManager

data class LocalSendDevice(val alias: String, val host: String, val port: Int)

/**
 * Minimal LocalSend v2 sender (https://github.com/localsend/protocol).
 *
 * LocalSend devices use self-signed certificates, so this client accepts any certificate.
 * That is acceptable on a home network for book files; pin the fingerprint before using it
 * anywhere less trusted.
 */
class LocalSendClient(
    private val ownAlias: String = "Bookend",
    private val ownDeviceModel: String = "Bookend",
    private val ownDeviceType: String = "desktop",
    private val ownFingerprint: String = UUID.randomUUID().toString(),
) {
    private val trustAll = object : X509TrustManager {
        override fun checkClientTrusted(chain: Array<X509Certificate>, authType: String) = Unit
        override fun checkServerTrusted(chain: Array<X509Certificate>, authType: String) = Unit
        override fun getAcceptedIssuers(): Array<X509Certificate> = emptyArray()
    }

    private val http: OkHttpClient = run {
        val ssl = SSLContext.getInstance("TLS").apply { init(null, arrayOf(trustAll), SecureRandom()) }
        OkHttpClient.Builder()
            .sslSocketFactory(ssl.socketFactory, trustAll)
            .hostnameVerifier { _, _ -> true }
            .connectTimeout(700, TimeUnit.MILLISECONDS)
            .readTimeout(60, TimeUnit.SECONDS)
            .writeTimeout(60, TimeUnit.SECONDS)
            .build()
    }

    /** Probes every address in the phone's /24 for a LocalSend receiver. */
    suspend fun scan(localIpv4: String): List<LocalSendDevice> = coroutineScope {
        val prefix = localIpv4.substringBeforeLast('.')
        (1..254).map { n ->
            async(Dispatchers.IO) { probe("$prefix.$n") }
        }.awaitAll().filterNotNull().filter { it.host != localIpv4 }
    }

    suspend fun probe(host: String, port: Int = PORT): LocalSendDevice? = withContext(Dispatchers.IO) {
        try {
            val req = Request.Builder().url("https://$host:$port/api/localsend/v2/info").build()
            http.newCall(req).execute().use { resp ->
                if (!resp.isSuccessful) return@use null
                val alias = JSONObject(resp.body?.string().orEmpty()).optString("alias", host)
                LocalSendDevice(alias, host, port)
            }
        } catch (_: Exception) {
            null
        }
    }

    /** Sends [file] to [device]. Throws if the receiver declines or the upload fails. */
    suspend fun send(device: LocalSendDevice, file: File, mimeType: String) = withContext(Dispatchers.IO) {
        val base = "https://${device.host}:${device.port}/api/localsend/v2"
        val fileId = UUID.randomUUID().toString()

        val prepare = JSONObject()
            .put("info", JSONObject()
                .put("alias", ownAlias)
                .put("version", "2.0")
                .put("deviceModel", ownDeviceModel)
                .put("deviceType", ownDeviceType)
                .put("fingerprint", ownFingerprint)
                .put("port", PORT)
                .put("protocol", "https")
                .put("download", false))
            .put("files", JSONObject().put(fileId, JSONObject()
                .put("id", fileId)
                .put("fileName", file.name)
                .put("size", file.length())
                .put("fileType", mimeType)))

        val prepareReq = Request.Builder()
            .url("$base/prepare-upload")
            .post(prepare.toString().toRequestBody("application/json".toMediaType()))
            .build()

        val (sessionId, token) = http.newCall(prepareReq).execute().use { resp ->
            when (resp.code) {
                200 -> Unit
                204 -> error("The Kobo accepted the request but wants no files.")
                403 -> error("The Kobo declined the transfer. Set LocalSend to auto-accept in KOReader.")
                else -> error("Kobo replied HTTP ${resp.code} to prepare-upload.")
            }
            val json = JSONObject(resp.body?.string().orEmpty())
            json.getString("sessionId") to json.getJSONObject("files").getString(fileId)
        }

        val uploadReq = Request.Builder()
            .url("$base/upload?sessionId=$sessionId&fileId=$fileId&token=$token")
            .post(file.asRequestBody(mimeType.toMediaType()))
            .build()
        http.newCall(uploadReq).execute().use { resp ->
            if (!resp.isSuccessful) error("Upload failed with HTTP ${resp.code}.")
        }
    }

    companion object {
        const val PORT = 53317
    }
}
