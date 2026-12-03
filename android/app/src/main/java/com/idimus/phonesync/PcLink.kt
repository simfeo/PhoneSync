package com.idimus.phonesync

import android.content.Context
import android.os.Build
import android.provider.Settings
import org.json.JSONArray
import org.json.JSONObject
import java.io.IOException
import java.io.InputStream
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.HttpURLConnection
import java.net.Inet4Address
import java.net.InetAddress
import java.net.NetworkInterface
import java.net.SocketTimeoutException
import java.net.URL
import java.net.URLEncoder

class PcError(val status: Int, message: String) : IOException(message)

object PhoneIdentity {
    fun id(context: Context): String = Settings.Secure.getString(context.contentResolver, Settings.Secure.ANDROID_ID) ?: "unknown"
    fun name(context: Context): String =
        Settings.Global.getString(context.contentResolver, Settings.Global.DEVICE_NAME) ?: Build.MODEL
}

object PcLink {
    // Broadcasts only reach the local network; over a VPN the remembered address is used instead.
    fun discover(timeoutMs: Int = 2500): List<FoundPc> {
        val found = LinkedHashMap<String, FoundPc>()
        DatagramSocket().use { socket ->
            socket.broadcast = true
            socket.soTimeout = 300
            val probe = "PHONESYNC_FIND_PC 1".toByteArray(Charsets.US_ASCII)
            val targets = buildList {
                add(InetAddress.getByName("255.255.255.255"))
                NetworkInterface.getNetworkInterfaces()?.toList().orEmpty()
                    .filter { it.isUp && !it.isLoopback }
                    .flatMap { it.interfaceAddresses }
                    .filter { it.address is Inet4Address }
                    .mapNotNullTo(this) { it.broadcast }
            }
            val deadline = System.currentTimeMillis() + timeoutMs
            var nextProbe = 0L
            val buffer = ByteArray(1024)
            while (System.currentTimeMillis() < deadline) {
                if (System.currentTimeMillis() >= nextProbe) {
                    targets.forEach { runCatching { socket.send(DatagramPacket(probe, probe.size, it, DISCOVERY_PORT)) } }
                    nextProbe = System.currentTimeMillis() + 800
                }
                try {
                    val packet = DatagramPacket(buffer, buffer.size)
                    socket.receive(packet)
                    val o = JSONObject(String(packet.data, 0, packet.length, Charsets.UTF_8))
                    if (o.optString("app") == "phonesync-pc") {
                        val id = o.getString("id")
                        found[id] = FoundPc(id, o.optString("name", "PC"), packet.address.hostAddress ?: continue,
                            o.optInt("port", PC_HTTP_PORT))
                    }
                } catch (ignored: SocketTimeoutException) {
                } catch (ignored: Exception) {
                }
            }
        }
        return found.values.toList()
    }
}

// Lets the PC show which phone has the app open. Only the remembered address is tried, with no
// discovery, and only while the PC is Connected; a sync finds the PC again if it moved.
object Presence {
    private fun client(context: Context): PcClient? {
        val pc = AppState.pc.value ?: return null
        if (!AppState.pcConnected.value) return null
        return PcClient(pc.host, pc.port, pc.token, PhoneIdentity.id(context), PhoneIdentity.name(context))
    }

    fun ping(context: Context) {
        runCatching { client(context)?.hello() }
    }

    fun bye(context: Context) {
        val c = client(context) ?: return
        Thread { runCatching { c.bye() } }.start()
    }
}

class PcClient(
    private val host: String,
    private val port: Int,
    private val token: String?,
    private val phoneId: String,
    private val phoneName: String,
) {
    fun hello(): JSONObject = request("GET", "/api/hello", null, timeoutMs = 3000)

    fun pair(code: String): JSONObject = request("POST", "/api/pair",
        JSONObject().put("code", code).put("phoneId", phoneId).put("name", phoneName).put("model", Build.MODEL))

    fun offer(files: List<MediaFile>): JSONObject {
        val list = JSONArray()
        files.forEach {
            list.put(JSONObject().put("id", it.id).put("name", it.name).put("size", it.size).put("modified", it.modified))
        }
        return request("POST", "/api/offer", JSONObject().put("files", list), timeoutMs = 60000)
    }

    fun upload(session: String, fileId: String, input: InputStream, length: Long, onBytes: (Long) -> Boolean) {
        val conn = open("PUT", "/api/upload?session=${enc(session)}&id=${enc(fileId)}", 30000)
        conn.doOutput = true
        conn.setFixedLengthStreamingMode(length)
        conn.setRequestProperty("Content-Type", "application/octet-stream")
        try {
            conn.outputStream.use { out ->
                val buffer = ByteArray(256 * 1024)
                while (true) {
                    val n = input.read(buffer)
                    if (n < 0) break
                    out.write(buffer, 0, n)
                    if (!onBytes(n.toLong())) throw IOException("Cancelled")
                }
            }
            check(conn)
        } finally {
            conn.disconnect()
        }
    }

    fun done(session: String): JSONObject = request("POST", "/api/done?session=${enc(session)}", JSONObject())

    fun bye(): JSONObject = request("POST", "/api/bye", JSONObject(), timeoutMs = 2000)

    private fun request(method: String, path: String, body: JSONObject?, timeoutMs: Int = 15000): JSONObject {
        val conn = open(method, path, timeoutMs)
        try {
            if (body != null) {
                val bytes = body.toString().toByteArray(Charsets.UTF_8)
                conn.doOutput = true
                conn.setFixedLengthStreamingMode(bytes.size)
                conn.setRequestProperty("Content-Type", "application/json")
                conn.outputStream.use { it.write(bytes) }
            }
            return check(conn)
        } finally {
            conn.disconnect()
        }
    }

    private fun open(method: String, path: String, timeoutMs: Int): HttpURLConnection {
        val conn = URL("http", host, port, path).openConnection() as HttpURLConnection
        conn.requestMethod = method
        conn.connectTimeout = minOf(timeoutMs, 5000)
        conn.readTimeout = timeoutMs
        conn.setRequestProperty("X-PhoneSync-Phone", phoneId)
        conn.setRequestProperty("X-PhoneSync-Name", enc(phoneName))
        token?.let { conn.setRequestProperty("X-PhoneSync-Token", it) }
        return conn
    }

    private fun check(conn: HttpURLConnection): JSONObject {
        val status = conn.responseCode
        val stream = if (status in 200..299) conn.inputStream else conn.errorStream
        val text = stream?.use { it.readBytes().toString(Charsets.UTF_8) }.orEmpty()
        val json = runCatching { JSONObject(text) }.getOrDefault(JSONObject())
        if (status !in 200..299) throw PcError(status, json.optString("error", "HTTP $status"))
        return json
    }

    // URLEncoder writes spaces as '+', which percent-decoding on the PC would keep literally.
    private fun enc(s: String) = URLEncoder.encode(s, "UTF-8").replace("+", "%20")
}
