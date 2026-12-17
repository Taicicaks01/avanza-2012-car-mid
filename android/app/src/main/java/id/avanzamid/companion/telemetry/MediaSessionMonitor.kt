package id.avanzamid.companion.telemetry

import android.content.ComponentName
import android.content.Context
import android.content.pm.PackageManager
import android.media.MediaMetadata
import android.media.session.MediaController
import android.media.session.MediaSessionManager
import android.media.session.PlaybackState
import android.os.Handler
import android.os.Looper
import androidx.core.app.NotificationManagerCompat

/**
 * Memantau sesi media aktif (judul & artis) lewat MediaSessionManager.
 * Membutuhkan akses notifikasi (NotificationListenerService) yang diaktifkan pengguna.
 */
class MediaSessionMonitor(
    context: Context,
    private val onTrackChanged: (title: String, artist: String, sourceLabel: String) -> Unit,
    private val onAccessChanged: (granted: Boolean) -> Unit
) {
    private val appContext = context.applicationContext
    private val handler = Handler(Looper.getMainLooper())
    private val sessionManager =
        appContext.getSystemService(Context.MEDIA_SESSION_SERVICE) as MediaSessionManager
    private val listenerComponent =
        ComponentName(appContext, MidNotificationListenerService::class.java)

    private var attached = false
    private var controllers: List<MediaController> = emptyList()
    private var active: MediaController? = null

    private val sessionsListener = MediaSessionManager.OnActiveSessionsChangedListener { list ->
        onSessionsChanged(list.orEmpty())
    }

    private val controllerCallback = object : MediaController.Callback() {
        override fun onMetadataChanged(metadata: MediaMetadata?) = reselectAndEmit()
        override fun onPlaybackStateChanged(state: PlaybackState?) = reselectAndEmit()
        override fun onSessionDestroyed() = reselectAndEmit()
    }

    fun start() {
        MediaAccessSignal.listener = { refreshAccess() }
        refreshAccess()
    }

    fun stop() {
        MediaAccessSignal.listener = null
        detach()
    }

    fun hasAccess(): Boolean =
        NotificationManagerCompat.getEnabledListenerPackages(appContext)
            .contains(appContext.packageName)

    /** Dipanggil saat akses notifikasi mungkin berubah (mis. pengguna kembali dari Pengaturan). */
    fun refreshAccess() {
        val granted = hasAccess()
        onAccessChanged(granted)
        if (granted && !attached) attach()
        if (!granted && attached) detach()
    }

    /** Kirim ulang info lagu terkini (mis. saat BLE baru tersambung). */
    fun emitCurrent() = reselectAndEmit()

    private fun attach() {
        try {
            sessionManager.addOnActiveSessionsChangedListener(sessionsListener, listenerComponent, handler)
            attached = true
            onSessionsChanged(sessionManager.getActiveSessions(listenerComponent))
        } catch (_: SecurityException) {
            attached = false
            onAccessChanged(false)
        }
    }

    private fun detach() {
        if (attached) {
            try {
                sessionManager.removeOnActiveSessionsChangedListener(sessionsListener)
            } catch (_: Exception) {
            }
        }
        attached = false
        controllers.forEach { it.unregisterCallback(controllerCallback) }
        controllers = emptyList()
        active = null
    }

    private fun onSessionsChanged(list: List<MediaController>) {
        controllers.forEach { it.unregisterCallback(controllerCallback) }
        controllers = list
        controllers.forEach { it.registerCallback(controllerCallback, handler) }
        reselectAndEmit()
    }

    private fun reselectAndEmit() {
        // Utamakan sesi yang sedang memutar; bila tidak ada, pakai sesi teratas yang masih punya metadata
        val playing = controllers.firstOrNull { it.playbackState?.state == PlaybackState.STATE_PLAYING }
        val candidate = playing ?: controllers.firstOrNull { c ->
            val s = c.playbackState?.state
            c.metadata != null && s != null && s != PlaybackState.STATE_STOPPED &&
                s != PlaybackState.STATE_NONE && s != PlaybackState.STATE_ERROR
        }
        active = candidate

        val meta = candidate?.metadata
        if (candidate == null || meta == null) {
            onTrackChanged("", "", "")
            return
        }

        val title = meta.getString(MediaMetadata.METADATA_KEY_TITLE)
            ?: meta.getString(MediaMetadata.METADATA_KEY_DISPLAY_TITLE)
            ?: ""
        val artist = meta.getString(MediaMetadata.METADATA_KEY_ARTIST)
            ?: meta.getString(MediaMetadata.METADATA_KEY_ALBUM_ARTIST)
            ?: meta.getString(MediaMetadata.METADATA_KEY_DISPLAY_SUBTITLE)
            ?: ""
        onTrackChanged(title, artist, appLabel(candidate.packageName))
    }

    private fun appLabel(pkg: String): String = try {
        val pm = appContext.packageManager
        pm.getApplicationLabel(pm.getApplicationInfo(pkg, 0)).toString()
    } catch (_: PackageManager.NameNotFoundException) {
        pkg
    }
}
