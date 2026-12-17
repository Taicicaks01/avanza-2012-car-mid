package id.avanzamid.companion.tts

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.os.SystemClock
import android.speech.tts.TextToSpeech
import android.speech.tts.UtteranceProgressListener
import id.avanzamid.companion.protocol.AlertSpeechPolicy
import id.avanzamid.companion.protocol.MidAlertType
import id.avanzamid.companion.state.MidStateStore
import java.util.Locale
import java.util.UUID

/**
 * Pembaca peringatan suara TTS Bahasa Indonesia dengan Audio Ducking otomatis
 * (mengecilkan volume musik Spotify/YouTube Music sementara saat berbicara, lalu mengembalikannya).
 */
class TtsAlertSpeaker(context: Context) : TextToSpeech.OnInitListener {

    private val appContext = context.applicationContext
    private val audioManager = appContext.getSystemService(Context.AUDIO_SERVICE) as AudioManager
    private val speechPolicy = AlertSpeechPolicy()
    private val activeUtterances = HashSet<String>()
    private val lock = Any()

    private val speechAudioAttributes: AudioAttributes = AudioAttributes.Builder()
        .setUsage(AudioAttributes.USAGE_ASSISTANCE_NAVIGATION_GUIDANCE)
        .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH)
        .build()

    private val audioFocusRequest: AudioFocusRequest = AudioFocusRequest.Builder(
        AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_MAY_DUCK
    )
        .setAudioAttributes(speechAudioAttributes)
        .setAcceptsDelayedFocusGain(false)
        .setWillPauseWhenDucked(false)
        .setOnAudioFocusChangeListener { /* Audio ducking ditangani otomatis oleh sistem */ }
        .build()

    private var tts: TextToSpeech? = TextToSpeech(appContext, this)

    @Volatile
    private var initialized: Boolean = false

    override fun onInit(status: Int) {
        val engine = tts ?: return
        if (status != TextToSpeech.SUCCESS) {
            initialized = false
            MidStateStore.update {
                it.copy(ttsReady = false, ttsStatusLabel = "Gagal menginisialisasi engine TTS Android")
            }
            return
        }

        engine.setAudioAttributes(speechAudioAttributes)
        engine.setSpeechRate(0.98f)
        engine.setPitch(1.0f)

        engine.setOnUtteranceProgressListener(object : UtteranceProgressListener() {
            override fun onStart(utteranceId: String?) = Unit

            override fun onDone(utteranceId: String?) {
                onUtteranceFinished(utteranceId)
            }

            @Deprecated("Deprecated in Java")
            override fun onError(utteranceId: String?) {
                onUtteranceFinished(utteranceId)
            }

            override fun onError(utteranceId: String?, errorCode: Int) {
                onUtteranceFinished(utteranceId)
            }

            override fun onStop(utteranceId: String?, interrupted: Boolean) {
                onUtteranceFinished(utteranceId)
            }
        })

        val indoLocale = Locale.forLanguageTag("id-ID")
        val langResult = engine.setLanguage(indoLocale)
        initialized = true

        val label = when (langResult) {
            TextToSpeech.LANG_MISSING_DATA, TextToSpeech.LANG_NOT_SUPPORTED -> {
                "TTS Aktif (Paket suara Bahasa Indonesia id-ID belum diunduh di HP)"
            }
            else -> "Siap (Bahasa Indonesia id-ID + Audio Ducking)"
        }

        MidStateStore.update {
            it.copy(ttsReady = true, ttsStatusLabel = label)
        }
    }

    /**
     * Mengucapkan peringatan `ALT|<KODE>` bila tidak sedang tertahan anti-spam cooldown.
     * Mengembalikan true jika diucapkan, false jika diabaikan karena duplikat berdekatan.
     */
    fun speakAlert(alert: MidAlertType, bypassCooldown: Boolean = false): Boolean {
        val nowMs = SystemClock.elapsedRealtime()
        if (!bypassCooldown && !speechPolicy.shouldSpeak(alert, nowMs)) {
            return false
        }

        val queueMode = if (speechPolicy.shouldFlushQueue(alert)) {
            TextToSpeech.QUEUE_FLUSH
        } else {
            TextToSpeech.QUEUE_ADD
        }

        speakInternal(alert.speechIndonesian, queueMode)
        return true
    }

    fun speakTestVoice(phrase: String = "Tes suara dashboard Avanza siap digunakan.") {
        speakInternal(phrase, TextToSpeech.QUEUE_FLUSH)
    }

    fun resetCooldowns() {
        speechPolicy.reset()
    }

    private fun speakInternal(text: String, queueMode: Int) {
        val engine = tts
        if (!initialized || engine == null) {
            return
        }

        val utteranceId = "mid_" + UUID.randomUUID().toString()
        synchronized(lock) {
            if (queueMode == TextToSpeech.QUEUE_FLUSH) {
                activeUtterances.clear()
            }
            activeUtterances.add(utteranceId)
            audioManager.requestAudioFocus(audioFocusRequest)
        }

        val res = engine.speak(text, queueMode, null, utteranceId)
        if (res == TextToSpeech.ERROR) {
            onUtteranceFinished(utteranceId)
        }
    }

    private fun onUtteranceFinished(utteranceId: String?) {
        synchronized(lock) {
            if (utteranceId != null) {
                activeUtterances.remove(utteranceId)
            } else {
                activeUtterances.clear()
            }
            if (activeUtterances.isEmpty()) {
                audioManager.abandonAudioFocusRequest(audioFocusRequest)
            }
        }
    }

    fun shutdown() {
        synchronized(lock) {
            activeUtterances.clear()
            audioManager.abandonAudioFocusRequest(audioFocusRequest)
        }
        initialized = false
        tts?.stop()
        tts?.shutdown()
        tts = null
    }
}
