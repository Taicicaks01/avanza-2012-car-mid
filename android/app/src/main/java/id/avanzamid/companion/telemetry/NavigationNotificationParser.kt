package id.avanzamid.companion.telemetry

import id.avanzamid.companion.protocol.MidNavDirection
import java.util.Locale

/**
 * Snapshot hasil ekstraksi satu langkah navigasi turn-by-turn (murni Kotlin tanpa API Android).
 */
data class NavRouteSnapshot(
    val direction: MidNavDirection,
    val distance: String,
    val street: String,
    val eta: String
)

/**
 * Parser murni notifikasi navigasi Google Maps / Maps Go / Waze (Bahasa Indonesia & Inggris).
 * Dipisahkan dari kelas Notification Android agar dapat diuji unit 100% di JVM.
 */
object NavigationNotificationParser {

    val SUPPORTED_PACKAGES: Set<String> = setOf(
        "com.google.android.apps.maps",
        "com.google.android.apps.mapslite",
        "com.waze"
    )

    private val NON_ROUTE_KEYWORDS = listOf(
        "berbagi lokasi",
        "sharing location",
        "mengunduh peta",
        "downloading offline",
        "linimasa",
        "your timeline",
        "kontribusi",
        "ulas tempat"
    )

    // Jarak di awal atau berdiri sendiri: mis. "150 m", "1,2 km", "500 meter", "0.8 km"
    private val LEADING_DISTANCE_REGEX = Regex(
        "^\\s*(\\d+(?:[.,]\\d+)?\\s*(?:km|m|meter|mil|mi|ft|yd))\\b(?:\\s*[·•\\-–—:|]\\s*(.*))?$",
        RegexOption.IGNORE_CASE
    )

    private val ANY_DISTANCE_REGEX = Regex(
        "\\b(\\d+(?:[.,]\\d+)?\\s*(?:km|m|meter|mil|mi|ft|yd))\\b",
        RegexOption.IGNORE_CASE
    )

    // Estimasi sisa waktu (mis. "12 mnt", "1 j 15 mnt", "14 min", "1 hr 5 min") atau jam tiba ("18.45" / "18:45")
    private val DURATION_ETA_REGEX = Regex(
        "\\b(\\d+\\s*(?:j|jam|hr|h)\\s*\\d*\\s*(?:mnt|menit|min|m)?|\\d+\\s*(?:mnt|menit|min))\\b",
        RegexOption.IGNORE_CASE
    )

    private val CLOCK_ETA_REGEX = Regex(
        "(?:tiba|eta)\\s*(\\d{1,2}[:.]\\d{2})|\\b(\\d{1,2}[:.]\\d{2})\\s*(?:eta|wita|wib|wit)?\\b",
        RegexOption.IGNORE_CASE
    )

    private val STRIP_TURN_PREFIX_REGEX = Regex(
        "^(?:belok\\s+tajam\\s+ke\\s+(?:kiri|kanan)|belok\\s+(?:kiri|kanan)|belok\\s+ke\\s+(?:kiri|kanan)|" +
            "agak\\s+ke\\s+(?:kiri|kanan)|serong\\s+(?:ke\\s+)?(?:kiri|kanan)|tetap\\s+di\\s+(?:kiri|kanan)|" +
            "terus\\s+lurus|lurus\\s+terus|lanjutkan|terus|" +
            "turn\\s+sharp\\s+(?:left|right)|turn\\s+slight\\s+(?:left|right)|turn\\s+(?:left|right)|" +
            "slight\\s+(?:left|right)|sharp\\s+(?:left|right)|keep\\s+(?:left|right)|continue\\s+straight|continue)" +
            "\\s+(?:ke|di|menuju|masuk\\s+ke|onto|on|toward|towards)\\s+",
        RegexOption.IGNORE_CASE
    )

    fun isSupportedPackage(packageName: String?): Boolean =
        packageName != null && SUPPORTED_PACKAGES.contains(packageName)

    fun parse(
        packageName: String,
        isOngoing: Boolean,
        category: String?,
        title: String?,
        text: String?,
        bigText: String? = null,
        subText: String? = null,
        tickerText: String? = null,
        iconHint: MidNavDirection? = null
    ): NavRouteSnapshot? {
        if (!isSupportedPackage(packageName)) return null
        val isNavCategory = category?.equals("navigation", ignoreCase = true) == true
        if (!isOngoing && !isNavCategory) return null

        val cleanTitle = normalizeLine(title)
        val cleanText = normalizeLine(text)
        val cleanBig = normalizeLine(bigText)
        val cleanSub = normalizeLine(subText)
        val cleanTicker = normalizeLine(tickerText)

        if (cleanTitle.isEmpty() && cleanText.isEmpty() && cleanBig.isEmpty()) {
            return null
        }

        val combinedLower = "$cleanTitle $cleanText $cleanBig $cleanSub".lowercase(Locale.ROOT)
        if (NON_ROUTE_KEYWORDS.any { combinedLower.contains(it) }) {
            return null
        }

        // 1. Pisahkan jarak manuver vs nama jalan / instruksi
        var distance = ""
        var rawInstruction = ""

        val titleDistMatch = LEADING_DISTANCE_REGEX.matchEntire(cleanTitle)
        val textDistMatch = LEADING_DISTANCE_REGEX.matchEntire(cleanText)

        when {
            titleDistMatch != null -> {
                distance = compactDistance(titleDistMatch.groupValues[1])
                val remainderInTitle = titleDistMatch.groupValues.getOrNull(2).orEmpty().trim()
                rawInstruction = when {
                    remainderInTitle.isNotEmpty() -> remainderInTitle
                    cleanText.isNotEmpty() -> cleanText
                    else -> firstNonDistanceLine(cleanBig)
                }
            }

            textDistMatch != null && textDistMatch.groupValues.getOrNull(2).isNullOrBlank() -> {
                distance = compactDistance(textDistMatch.groupValues[1])
                rawInstruction = cleanTitle.ifEmpty { firstNonDistanceLine(cleanBig) }
            }

            textDistMatch != null -> {
                distance = compactDistance(textDistMatch.groupValues[1])
                val rem = textDistMatch.groupValues[2].trim()
                rawInstruction = cleanTitle.ifEmpty { rem }
            }

            else -> {
                // Cari angka jarak di awal bigText atau di dalam teks instruksi
                val anyDist = ANY_DISTANCE_REGEX.find(cleanTitle)
                    ?: ANY_DISTANCE_REGEX.find(cleanText)
                if (anyDist != null) {
                    distance = compactDistance(anyDist.groupValues[1])
                }
                rawInstruction = when {
                    cleanTitle.isNotEmpty() && cleanText.isNotEmpty() &&
                        !cleanText.equals(cleanTitle, ignoreCase = true) &&
                        cleanTitle.length <= 16 -> cleanText
                    cleanTitle.isNotEmpty() -> cleanTitle
                    else -> cleanText
                }
            }
        }

        // 2. Deteksi arah manuver dari gabungan seluruh teks (prioritas frasa paling spesifik),
        //    lalu fallback ke petunjuk bitmap ikon panah Google Maps jika teks hanya berisi nama jalan.
        val maneuverCorpus = listOf(cleanBig, cleanTitle, cleanText, cleanTicker)
            .filter { it.isNotEmpty() }
            .joinToString(" | ")
        val detectedDir = detectDirectionFromText(maneuverCorpus)
            ?: iconHint
            ?: MidNavDirection.STRAIGHT

        if (detectedDir == MidNavDirection.ARRIVE && distance.isEmpty()) {
            distance = "0 m"
        }

        // 3. Ringkas nama jalan agar muat & langsung terbaca di OLED 128x32
        val conciseStreet = simplifyStreetInstruction(rawInstruction).ifEmpty {
            detectedDir.labelId
        }

        // 4. Ekstrak ETA singkat dari subText (atau baris tambahan)
        val eta = extractEta(cleanSub)

        return NavRouteSnapshot(
            direction = detectedDir,
            distance = distance,
            street = conciseStreet,
            eta = eta
        )
    }

    fun detectDirectionFromText(corpus: String): MidNavDirection? {
        if (corpus.isBlank()) return null
        val s = corpus.lowercase(Locale.ROOT)

        // 1. Tiba di tujuan
        if (containsAny(s, "tiba di", "sampai di", "anda telah tiba", "tujuan ada di", "you have arrived", "destination is on", "arrive at")) {
            return MidNavDirection.ARRIVE
        }
        // 2. Putar balik
        if (containsAny(s, "putar balik", "balik arah", "u-turn", "u turn")) {
            return MidNavDirection.UTURN
        }
        // 3. Bundaran
        if (containsAny(s, "bundaran", "roundabout", "rotary")) {
            return MidNavDirection.ROUNDABOUT
        }
        // 4. Belok tajam kiri / kanan
        if (containsAny(s, "tajam ke kiri", "belok tajam kiri", "sharp left", "hard left")) {
            return MidNavDirection.SHARP_LEFT
        }
        if (containsAny(s, "tajam ke kanan", "belok tajam kanan", "sharp right", "hard right")) {
            return MidNavDirection.SHARP_RIGHT
        }
        // 5. Serong / tetap / ambil jalur kiri & kanan
        if (containsAny(
                s,
                "agak ke kiri", "serong kiri", "serong ke kiri", "tetap di kiri",
                "ambil jalur kiri", "ambil kiri", "keluar di kiri",
                "slight left", "keep left", "bear left", "fork left", "exit left"
            )
        ) {
            return MidNavDirection.SLIGHT_LEFT
        }
        if (containsAny(
                s,
                "agak ke kanan", "serong kanan", "serong ke kanan", "tetap di kanan",
                "ambil jalur kanan", "ambil kanan", "keluar di kanan",
                "slight right", "keep right", "bear right", "fork right", "exit right"
            )
        ) {
            return MidNavDirection.SLIGHT_RIGHT
        }
        // 6. Belok kiri / kanan standar
        if (containsAny(s, "belok kiri", "belok ke kiri", "ke kiri", "turn left", "left onto")) {
            return MidNavDirection.LEFT
        }
        if (containsAny(s, "belok kanan", "belok ke kanan", "ke kanan", "turn right", "right onto")) {
            return MidNavDirection.RIGHT
        }
        // 7. Gabung / ramp tol
        if (containsAny(s, "gabung", "masuk ke tol", "masuk jalan tol", "jalan keluar", "keluar tol", "merge", "take exit", "on-ramp", "off-ramp")) {
            return MidNavDirection.MERGE
        }
        // 8. Lurus
        if (containsAny(s, "lurus", "terus di", "lanjutkan", "ikuti ", "ke arah ", "head ", "continue", "straight")) {
            return MidNavDirection.STRAIGHT
        }
        return null
    }

    private fun simplifyStreetInstruction(raw: String): String {
        val singleLine = raw.lineSequence().firstOrNull { it.isNotBlank() }?.trim().orEmpty()
        if (singleLine.isEmpty()) return ""
        val stripped = STRIP_TURN_PREFIX_REGEX.replace(singleLine, "").trim()
        return if (stripped.length >= 3) stripped else singleLine
    }

    private fun extractEta(subText: String): String {
        if (subText.isEmpty()) return ""
        val dur = DURATION_ETA_REGEX.find(subText)?.groupValues?.getOrNull(1)?.trim()
        if (!dur.isNullOrEmpty()) {
            return dur
                .replace(Regex("\\bmenit\\b", RegexOption.IGNORE_CASE), "mnt")
                .replace(Regex("\\bjam\\b", RegexOption.IGNORE_CASE), "j")
                .replace(Regex("\\s+"), " ")
        }
        val clk = CLOCK_ETA_REGEX.find(subText)
        if (clk != null) {
            val t = clk.groupValues[1].ifEmpty { clk.groupValues[2] }
            if (t.isNotEmpty()) return t.replace('.', ':')
        }
        return ""
    }

    private fun compactDistance(rawDist: String): String {
        return rawDist.trim()
            .replace(Regex("\\bmeter\\b", RegexOption.IGNORE_CASE), "m")
            .replace(Regex("\\s+"), " ")
    }

    private fun firstNonDistanceLine(bigText: String): String {
        for (line in bigText.lineSequence()) {
            val clean = line.trim()
            if (clean.isNotEmpty() && !LEADING_DISTANCE_REGEX.matches(clean)) {
                return clean
            }
        }
        return ""
    }

    private fun normalizeLine(cs: String?): String {
        if (cs.isNullOrBlank()) return ""
        return cs.replace('\u00A0', ' ')
            .lines()
            .map { it.trim() }
            .filter { it.isNotEmpty() }
            .joinToString("\n")
    }

    private fun containsAny(haystack: String, vararg needles: String): Boolean {
        for (n in needles) {
            if (haystack.contains(n)) return true
        }
        return false
    }
}
