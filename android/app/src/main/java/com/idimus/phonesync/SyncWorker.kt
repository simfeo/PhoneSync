package com.idimus.phonesync

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import androidx.work.Constraints
import androidx.work.CoroutineWorker
import androidx.work.ExistingPeriodicWorkPolicy
import androidx.work.ExistingWorkPolicy
import androidx.work.ForegroundInfo
import androidx.work.NetworkType
import androidx.work.OneTimeWorkRequestBuilder
import androidx.work.OutOfQuotaPolicy
import androidx.work.PeriodicWorkRequestBuilder
import androidx.work.WorkManager
import androidx.work.WorkerParameters
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.util.concurrent.TimeUnit

object Sync {
    private const val NOW = "sync-now"
    private const val AUTO = "sync-auto"

    fun now(context: Context) {
        val request = OneTimeWorkRequestBuilder<SyncWorker>()
            .setExpedited(OutOfQuotaPolicy.RUN_AS_NON_EXPEDITED_WORK_REQUEST)
            .build()
        WorkManager.getInstance(context).enqueueUniqueWork(NOW, ExistingWorkPolicy.KEEP, request)
    }

    fun cancel(context: Context) {
        WorkManager.getInstance(context).cancelUniqueWork(NOW)
        WorkManager.getInstance(context).cancelUniqueWork(AUTO)
        AppState.autoSync.value.let { if (it) setAuto(context, true) }
    }

    // Off by default; when on, Android runs it roughly every 15 minutes on an unmetered network.
    fun setAuto(context: Context, enabled: Boolean) {
        AppState.setAutoSync(enabled)
        val wm = WorkManager.getInstance(context)
        if (!enabled) {
            wm.cancelUniqueWork(AUTO)
            return
        }
        val request = PeriodicWorkRequestBuilder<SyncWorker>(15, TimeUnit.MINUTES)
            .setConstraints(Constraints.Builder().setRequiredNetworkType(NetworkType.UNMETERED).build())
            .build()
        wm.enqueueUniquePeriodicWork(AUTO, ExistingPeriodicWorkPolicy.KEEP, request)
    }
}

class SyncWorker(context: Context, params: WorkerParameters) : CoroutineWorker(context, params) {

    private fun str(id: Int, vararg args: Any): String = applicationContext.getString(id, *args)

    override suspend fun getForegroundInfo(): ForegroundInfo = foregroundInfo(str(R.string.work_looking_any), 0, 0)

    override suspend fun doWork(): Result = withContext(Dispatchers.IO) {
        AppState.init(applicationContext)
        val pc = AppState.pc.value ?: return@withContext finish(str(R.string.work_pair_first), failed = true)
        if (!AppState.pcConnected.value) return@withContext finish(str(R.string.work_disconnected, pc.name))
        runCatching { setForeground(foregroundInfo(str(R.string.work_looking, pc.name), 0, 0)) }
        report(SyncProgress(running = true, stage = str(R.string.work_looking, pc.name)))

        try {
            val phoneId = PhoneIdentity.id(applicationContext)
            val phoneName = PhoneIdentity.name(applicationContext)
            var target = pc
            var client = PcClient(target.host, target.port, target.token, phoneId, phoneName)
            var hello = runCatching { client.hello() }.getOrNull()
            if (hello == null || hello.optString("id") != pc.id) {
                // The PC may have a new address; ask the local network.
                val found = PcLink.discover().firstOrNull { it.id == pc.id }
                    ?: return@withContext finish(str(R.string.work_not_found, pc.name), failed = true)
                target = pc.copy(host = found.host, port = found.port)
                AppState.savePc(target)
                client = PcClient(target.host, target.port, target.token, phoneId, phoneName)
                hello = client.hello()
            }
            if (!hello.optBoolean("paired"))
                return@withContext finish(str(R.string.work_unknown_phone, pc.name), failed = true)
            if (hello.optBoolean("paused"))
                return@withContext finish(str(R.string.work_paused, pc.name))

            report(SyncProgress(running = true, stage = str(R.string.work_reading)))
            val pathsJson = hello.optJSONArray("paths")
            val paths = (0 until (pathsJson?.length() ?: 0)).map { pathsJson!!.getString(it) }.ifEmpty { listOf("DCIM/Camera") }
            val files = MediaIndex.list(applicationContext, paths)

            report(SyncProgress(running = true, stage = str(R.string.work_comparing, pc.name)))
            val offer = client.offer(files)
            val session = offer.getString("session")
            val folder = offer.optString("folder")
            val wantJson = offer.getJSONArray("want")
            val byId = files.associateBy { it.id }
            val wanted = (0 until wantJson.length()).mapNotNull { byId[wantJson.getString(it)] }
            if (wanted.isEmpty()) {
                client.done(session)
                return@withContext finish(str(R.string.work_up_to_date, pc.name))
            }

            val totalBytes = wanted.sumOf { it.size }
            var doneBytes = 0L
            var copied = 0
            var failed = 0
            for ((index, file) in wanted.withIndex()) {
                if (isStopped) break
                report(SyncProgress(true, str(R.string.work_sending, pc.name), file.name, index, wanted.size, doneBytes, totalBytes))
                runCatching { setForeground(foregroundInfo(str(R.string.work_sending_count, index + 1, wanted.size), index, wanted.size)) }
                val opened = MediaIndex.open(applicationContext, file.id)
                if (opened == null) {
                    failed++
                    continue
                }
                val (stream, length) = opened
                val ok = runCatching {
                    stream.use { input ->
                        client.upload(session, file.id, input, length) { n ->
                            doneBytes += n
                            AppState.progress.value = AppState.progress.value.copy(bytesDone = doneBytes)
                            !isStopped
                        }
                    }
                }.isSuccess
                if (ok) copied++ else failed++
            }
            runCatching { client.done(session) }
            if (copied > 0) AppState.recordSync(pc.name, copied, folder)
            when {
                isStopped -> finish(str(R.string.work_stopped, copied))
                failed > 0 -> finish(str(R.string.work_partial, copied, failed), failed = true)
                else -> finish(str(R.string.work_sent, copied, folder))
            }
        } catch (e: PcError) {
            when {
                e.status == 403 && e.message == "paused" -> finish(str(R.string.work_paused, pc.name))
                e.status == 409 -> finish(str(R.string.work_busy, pc.name), failed = true)
                else -> finish(str(R.string.work_refused, e.message ?: ""), failed = true)
            }
        } catch (e: Exception) {
            finish(str(R.string.work_lost, e.message ?: e.javaClass.simpleName), failed = true)
        }
    }

    private fun report(progress: SyncProgress) {
        AppState.progress.value = progress
    }

    // Always succeed so WorkManager does not retry; the outcome is shown in the app instead.
    private fun finish(message: String, failed: Boolean = false): Result {
        AppState.progress.value = SyncProgress(running = false, result = message, failed = failed)
        return Result.success()
    }

    private fun foregroundInfo(text: String, done: Int, total: Int): ForegroundInfo {
        val manager = applicationContext.getSystemService(NotificationManager::class.java)
        manager.createNotificationChannel(NotificationChannel(CHANNEL, str(R.string.notify_channel), NotificationManager.IMPORTANCE_LOW))
        val open = PendingIntent.getActivity(applicationContext, 0,
            Intent(applicationContext, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
        val notification = Notification.Builder(applicationContext, CHANNEL)
            .setSmallIcon(R.drawable.ic_stat_sync)
            .setContentTitle(str(R.string.app_name))
            .setContentText(text)
            .setContentIntent(open)
            .setOngoing(true)
            .apply { if (total > 0) setProgress(total, done, false) else setProgress(0, 0, true) }
            .build()
        return ForegroundInfo(NOTIFICATION_ID, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC)
    }

    private companion object {
        const val CHANNEL = "sync"
        const val NOTIFICATION_ID = 1
    }
}
