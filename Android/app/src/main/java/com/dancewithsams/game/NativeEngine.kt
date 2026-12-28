package com.dancewithsams.game

import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sqrt

object NativeEngine {
    init {
        System.loadLibrary("dancewithsams")
    }

    @JvmStatic external fun surfaceCreated()
    @JvmStatic external fun surfaceChanged(w: Int, h: Int)

    @JvmStatic external fun audioStart()
    @JvmStatic external fun audioStop()
    @JvmStatic external fun audioSetMuted(muted: Boolean)
    @JvmStatic external fun audioSilence()
    @JvmStatic external fun audioBoom(v: Float)

    @JvmStatic external fun loadGame(sortie: Int, layout: Int, diff: Int, airframe: Int, attract: Boolean)
    @JvmStatic external fun loadSurvival(layout: Int, diff: Int, airframe: Int)
    @JvmStatic external fun startKillCam(): Boolean
    @JvmStatic external fun endKillCam()
    @JvmStatic external fun setInput(roll: Float, pitch: Float, throttle: Float, rudder: Float)
    @JvmStatic external fun dropBomb()
    @JvmStatic external fun releaseChaff()
    @JvmStatic external fun clearHitFlash()

    @JvmStatic external fun stepAndRender(
        dt: Float, playing: Boolean, attract: Boolean,
        firstPerson: Boolean, dither: Boolean, wobble: Boolean, sharp: Boolean,
        replayMode: Boolean, killCamMode: Boolean
    ): Int

    @JvmStatic external fun openReplay()
    @JvmStatic external fun closeReplay()
    @JvmStatic external fun replayToggle()
    @JvmStatic external fun replayCycleSpeed()
    @JvmStatic external fun replayToggleFollow()
    @JvmStatic external fun replayScrub(t: Float)
    @JvmStatic external fun replayDrag(dx: Float, dy: Float)
    @JvmStatic external fun replayZoom(factor: Float)

    @JvmStatic external fun getStageInfo(sortie: Int): String
    @JvmStatic external fun getFinalSortie(): Int
    @JvmStatic external fun getAirframeBombs(airframe: Int, diff: Int): Int
    @JvmStatic external fun getAirframeChaff(airframe: Int, diff: Int): Int
    @JvmStatic external fun getSnapshot(): FloatArray
    @JvmStatic external fun getSnapshotStrings(): String
}

data class StageInfo(
    val id: Int,
    val name: String,
    val map: String,
    val sky: String,
    val sams: Int,
    val targets: Int,
    val moving: Int
) {
    companion object {
        val SURVIVAL = StageInfo(0, "SURVIVAL", "MOUNTAINS", "DUSK", 24, 0, 0)
        fun load(sortie: Int): StageInfo {
            val parts = NativeEngine.getStageInfo(sortie).split("|")
            return StageInfo(
                parts[0].toInt(), parts[1], parts[2], parts[3],
                parts[4].toInt(), parts[5].toInt(), parts[6].toInt()
            )
        }
    }
}

enum class Screen { MENU, TITLE, PLAYING, PAUSED, DEBRIEF, REPLAY, INITIALS, SCORES, KILLCAM }

enum class MenuItem {
    NONE,
    MISSION, LEVEL, JET, FLY, SETTINGS, TROPHIES,
    RESUME, RESTART, QUIT, NEXT, AGAIN, REPLAY,
    GYRO, FIRST_PERSON, SHARP, INVERT, BOMB_LEFT, DITHER, WOBBLE, SOUND, DONE,
    FOLLOW, PLAY, SPEED, SCRUB,
    SURVIVAL, SCORES
}

enum class Airframe(val raw: Int, val label: String, val blurb: String) {
    STRIKER(0, "STRIKER", "Heavy load. Built to take a hit."),
    GHOST(1, "GHOST", "Hard to see on radar. Fragile.");

    companion object {
        fun fromRaw(v: Int): Airframe = if (v == 1) GHOST else STRIKER
    }
}

enum class Difficulty(val raw: Int, val label: String) {
    EASY(0, "EASY"),
    MEDIUM(1, "MEDIUM"),
    HARD(2, "HARD"),
    TOP_GUN(3, "TOP GUN");

    companion object {
        fun fromRaw(v: Int): Difficulty = entries.firstOrNull { it.raw == v } ?: MEDIUM
    }
}

enum class Medal(val raw: Int, val label: String) {
    NONE(0, "NO MEDAL"),
    BRONZE(1, "BRONZE"),
    SILVER(2, "SILVER"),
    GOLD(3, "GOLD");

    companion object {
        fun fromRaw(v: Int): Medal = entries.firstOrNull { it.raw == v } ?: NONE
    }
}

enum class Trophy(val raw: String, val title: String, val detail: String) {
    UNTOUCHED("untouched", "UNTOUCHED", "Win without taking damage"),
    DANCER("dancer", "SAM DANCER", "Win after defeating 12 missiles"),
    WEASEL("weasel", "WILD WEASEL", "Win with every site at the targets destroyed"),
    BULLSEYE("bullseye", "BULLSEYE", "Hit 2+ targets, one bomb each"),
    QUICK("quick", "QUICKSTEP", "Win in 60% of par time"),
    LONG_HAUL("longHaul", "ONE TANK", "Win stage 9 or later without landing"),
    BUTTER("butter", "BUTTER", "Touch down under 300 ft/min"),
    ACE("ace", "ACE", "Earn gold on every stage")
}

class ScoreBoard {
    data class Entry(
        val name: String,
        val score: Int,
        val seconds: Int,
        val dodged: Int,
        val jet: Int,
        val level: Int
    )

    companion object {
        const val SIZE = 10
    }

    val entries = ArrayList<Entry>()

    fun makes(score: Int): Boolean =
        score > 0 && (entries.size < SIZE || score > entries.last().score)

    fun record(name: String, score: Int, seconds: Int, dodged: Int, jet: Int, level: Int): Int? {
        if (!makes(score)) return null
        val clean = sanitize(name)
        val e = Entry(clean, score, seconds, dodged, jet, level)
        var idx = entries.indexOfFirst { score > it.score }
        if (idx < 0) idx = entries.size
        entries.add(idx, e)
        if (entries.size > SIZE) entries.removeAt(entries.lastIndex)
        return idx
    }

    fun serialize(): String =
        entries.joinToString(";") { "${it.name},${it.score},${it.seconds},${it.dodged},${it.jet},${it.level}" }

    fun load(raw: String) {
        entries.clear()
        if (raw.isBlank()) return
        for (part in raw.split(";")) {
            val cols = part.split(",")
            if (cols.size != 6) continue
            val sc = cols[1].toIntOrNull() ?: continue
            val sec = cols[2].toIntOrNull() ?: 0
            val dod = cols[3].toIntOrNull() ?: 0
            val jet = cols[4].toIntOrNull() ?: 0
            val lvl = cols[5].toIntOrNull() ?: 1
            entries.add(Entry(sanitize(cols[0]), sc, sec, dod, jet, lvl))
        }
        if (entries.size > SIZE) entries.subList(SIZE, entries.size).clear()
    }

    private fun sanitize(s: String): String {
        val sb = StringBuilder()
        for (c in s.uppercase()) {
            if (c in 'A'..'Z' && sb.length < 3) sb.append(c)
        }
        while (sb.length < 3) sb.append('A')
        return sb.toString()
    }
}

class Initials(initial: String = "AAA") {
    private val letters = CharArray(3) { 'A' }
    var slot: Int = 0
        set(value) { field = value.coerceIn(0, 2) }

    init {
        setText(initial)
    }

    fun setText(s: String) {
        val up = s.uppercase().filter { it in 'A'..'Z' }
        for (i in 0..2) letters[i] = if (i < up.length) up[i] else 'A'
        slot = 0
    }

    val text: String get() = String(letters)

    fun turn(i: Int, delta: Int) {
        val k = i.coerceIn(0, 2)
        val n = ((letters[k] - 'A') + delta).mod(26)
        letters[k] = ('A'.code + n).toChar()
        slot = k
    }

    fun type(ch: Char) {
        val up = ch.uppercaseChar()
        if (up !in 'A'..'Z') return
        letters[slot] = up
        if (slot < 2) slot++
    }

    fun backspace() {
        if (slot > 0) slot--
    }
}

class MenuPad {
    private var armed = false
    private var dirX = 0
    private var dirY = 0
    private var timer = 0f

    fun reset() {
        armed = false
        dirX = 0
        dirY = 0
        timer = 0f
    }

    fun step(ax: Float, ay: Float, dt: Float): Pair<Int, Int> {
        val dx = if (abs(ax) >= abs(ay) && abs(ax) > 0.45f) (if (ax > 0f) 1 else -1) else 0
        val dy = if (dx == 0 && abs(ay) > 0.45f) (if (ay > 0f) 1 else -1) else 0
        if (dx == 0 && dy == 0) {
            armed = true
            dirX = 0; dirY = 0; timer = 0f
            return 0 to 0
        }
        if (!armed) return 0 to 0
        if (dx != dirX || dy != dirY) {
            dirX = dx; dirY = dy; timer = 0.36f
            return dx to dy
        }
        timer -= dt
        if (timer <= 0f) {
            timer = 0.13f
            return dx to dy
        }
        return 0 to 0
    }
}

class PadPower {
    companion object {
        const val IDLE = 0.22f
    }
    fun step(throttle: Float, input: Float, dt: Float): Float {
        if (abs(input) > 0.01f) return (throttle + input * dt * 0.75f).coerceIn(0f, 1f)
        val diff = IDLE - throttle
        val step = min(abs(diff), dt * 0.45f)
        return throttle + (if (diff > 0f) step else -step)
    }
}

class Snapshot(val f: FloatArray, rawStrings: String) {
    val valid: Boolean = f.size >= 122
    val strings: List<String> = rawStrings.split("\n")

    val time get() = f[0]
    val jetAlive get() = f[1] > 0.5f
    val onGround get() = f[2] > 0.5f
    val speed get() = f[3]
    val jetX get() = f[4]; val jetY get() = f[5]; val jetZ get() = f[6]
    val heading get() = f[7]
    val pitchAngle get() = f[8]
    val bankAngle get() = f[9]
    val shownG get() = f[10]
    val hp get() = f[11]
    val fuel get() = f[12]
    val stall get() = f[13]
    val stalled get() = f[14] > 0.5f
    val agl get() = f[15]
    val bombsLeft get() = f[16].toInt()
    val chaffLeft get() = f[17].toInt()
    val targetsLeft get() = f[18].toInt()
    val samsCount get() = f[19].toInt()
    val egress get() = f[20] > 0.5f
    val exitDegrees get() = f[21].toInt()
    val exitDistNm get() = f[22]
    val needsBase get() = f[23] > 0.5f
    val showGuides get() = f[24] > 0.5f
    val servicing get() = f[25] > 0.5f
    val groundWarning get() = f[26] > 0.5f
    val radarLocked get() = f[27] > 0.5f
    val inboundCount get() = f[28].toInt()
    val closestClock get() = f[29].toInt()
    val landingDir get() = f[31]
    val hasIls get() = f[32] > 0.5f
    val ilsCourse get() = f[33]
    val ilsSlope get() = f[34]
    val hasApproach get() = f[35] > 0.5f
    val approachGood get() = f[36] > 0.5f
    val hasImpact get() = f[37] > 0.5f
    val hasBombLock get() = f[38] > 0.5f
    val bombBlocked get() = f[39] > 0.5f
    val outcome get() = f[40].toInt()
    val medal get() = Medal.fromRaw(f[41].toInt())
    val rating get() = f[42].toInt()
    val score get() = f[43].toInt()
    val evaded get() = f[44].toInt()
    val samsKilled get() = f[45].toInt()
    val gunsKilled get() = f[46].toInt()
    val damageTaken get() = f[47]
    val parTime get() = f[48]
    val stageId get() = f[49].toInt()
    val difficulty get() = Difficulty.fromRaw(f[50].toInt())

    val camX get() = f[51]; val camY get() = f[52]; val camZ get() = f[53]
    val camIx get() = f[54]; val camIy get() = f[55]; val camIz get() = f[56]; val camR get() = f[57]
    val camTanY get() = f[58]; val camAspect get() = f[59]

    val replayTime get() = f[60]; val replayLength get() = f[61]
    val replayPlaying get() = f[62] > 0.5f; val replaySpeed get() = f[63]; val replayFollow get() = f[64] > 0.5f
    val fwdX get() = f[65]; val fwdY get() = f[66]; val fwdZ get() = f[67]
    val velX get() = f[68]; val velY get() = f[69]; val velZ get() = f[70]
    val impX get() = f[71]; val impY get() = f[72]; val impZ get() = f[73]
    val lockX get() = f[74]; val lockY get() = f[75]; val lockZ get() = f[76]
    val exitX get() = f[77]; val exitY get() = f[78]; val exitZ get() = f[79]
    val inputRoll get() = f[80]; val inputPitch get() = f[81]

    val samEntries get() = f[82].toInt()
    val gunEntries get() = f[83].toInt()
    val tgtEntries get() = f[84].toInt()
    val mslEntries get() = f[85].toInt()

    val replayJetValid get() = f[86] > 0.5f
    val replayJetX get() = f[87]; val replayJetY get() = f[88]; val replayJetZ get() = f[89]; val replayJetSpeed get() = f[90]

    // v1.5 fields
    val survival get() = f[91] > 0.5f
    val survived get() = f[92]
    val wave get() = f[93].toInt()
    val countdown get() = f[94]
    val bay get() = f[95]
    val visibility get() = f[96]
    val airframe get() = Airframe.fromRaw(f[97].toInt())
    val hasBay get() = f[98] > 0.5f
    val lockRange get() = f[99]
    val fullLoad get() = f[100].toInt()
    val chaffLoad get() = f[101].toInt()
    val gear get() = f[102]
    val strikeOn get() = f[103] > 0.5f
    val seeker get() = f[104]
    val updatedAt get() = f[105]
    val strikeCue get() = f[106].toInt() // -1 none, 0 TooFar, 1 TurnIn, 2 Locking, 3 Ready, 4 TooClose
    val fuse get() = f[107] // < 0 none
    val hasShock get() = f[108] > 0.5f
    val shockGapNm get() = f[109]
    val shockLeftM get() = f[110]
    val hasStrikeTarget get() = f[111] > 0.5f
    val strikeTargetX get() = f[112]; val strikeTargetY get() = f[113]; val strikeTargetZ get() = f[114]
    val killCamValid get() = f[115] > 0.5f
    val killCamJetX get() = f[116]; val killCamJetY get() = f[117]; val killCamJetZ get() = f[118]
    val killCamAwayM get() = f[119]
    val bombEntries get() = f[120].toInt()
    val moverLaneFloats get() = f[121].toInt()

    val samOffset get() = 122
    val gunOffset get() = samOffset + samEntries * 6
    val tgtOffset get() = gunOffset + gunEntries * 5
    val mslOffset get() = tgtOffset + tgtEntries * 12
    val bombOffset get() = mslOffset + mslEntries * 7
    val laneOffset get() = bombOffset + bombEntries * 3

    val message get() = strings.getOrElse(0) { "" }
    val approachText get() = strings.getOrElse(1) { "" }
    val replayNote get() = strings.getOrElse(2) { "" }
    val earnedTrophies: List<Trophy>
        get() {
            val raw = strings.getOrElse(3) { "" }
            if (raw.isEmpty()) return emptyList()
            return raw.split(",").mapNotNull { k -> Trophy.entries.firstOrNull { it.raw == k } }
        }

    fun rotateByCamInv(dx: Float, dy: Float, dz: Float): FloatArray {
        val ix = -camIx; val iy = -camIy; val iz = -camIz; val r = camR
        val tx = 2f * (iy * dz - iz * dy)
        val ty = 2f * (iz * dx - ix * dz)
        val tz = 2f * (ix * dy - iy * dx)
        return floatArrayOf(
            dx + r * tx + (iy * tz - iz * ty),
            dy + r * ty + (iz * tx - ix * tz),
            dz + r * tz + (ix * ty - iy * tx)
        )
    }

    fun ndcDir(dx: Float, dy: Float, dz: Float): FloatArray? {
        val v = rotateByCamInv(dx, dy, dz)
        val len = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])
        if (v[2] >= -0.01f * max(1f, len)) return null
        return floatArrayOf(v[0] / -v[2] / (camTanY * camAspect), v[1] / -v[2] / camTanY)
    }

    fun project(wx: Float, wy: Float, wz: Float, viewW: Float, viewH: Float): FloatArray? {
        val n = ndcDir(wx - camX, wy - camY, wz - camZ) ?: return null
        return floatArrayOf(viewW * 0.5f + n[0] * viewW * 0.5f, viewH * 0.5f - n[1] * viewH * 0.5f)
    }
}
