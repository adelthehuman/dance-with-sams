package com.dancewithsams.game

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

    @JvmStatic external fun loadGame(sortie: Int, layout: Int, diff: Int, attract: Boolean)
    @JvmStatic external fun setInput(roll: Float, pitch: Float, throttle: Float, rudder: Float)
    @JvmStatic external fun dropBomb()
    @JvmStatic external fun releaseChaff()
    @JvmStatic external fun clearHitFlash()

    @JvmStatic external fun stepAndRender(
        dt: Float, playing: Boolean, menu: Boolean,
        firstPerson: Boolean, dither: Boolean, wobble: Boolean, sharp: Boolean, replayMode: Boolean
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
        fun load(sortie: Int): StageInfo {
            val parts = NativeEngine.getStageInfo(sortie).split("|")
            return StageInfo(
                parts[0].toInt(), parts[1], parts[2], parts[3],
                parts[4].toInt(), parts[5].toInt(), parts[6].toInt()
            )
        }
    }
}

enum class Screen { MENU, TITLE, PLAYING, PAUSED, DEBRIEF, REPLAY }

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

class Snapshot(val f: FloatArray, rawStrings: String) {
    val valid: Boolean = f.size >= 91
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

    val samOffset get() = 91
    val gunOffset get() = samOffset + samEntries * 6
    val tgtOffset get() = gunOffset + gunEntries * 5
    val mslOffset get() = tgtOffset + tgtEntries * 6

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
        val len = kotlin.math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])
        if (v[2] >= -0.01f * maxOf(1f, len)) return null
        return floatArrayOf(v[0] / -v[2] / (camTanY * camAspect), v[1] / -v[2] / camTanY)
    }

    fun project(wx: Float, wy: Float, wz: Float, viewW: Float, viewH: Float): FloatArray? {
        val n = ndcDir(wx - camX, wy - camY, wz - camZ) ?: return null
        return floatArrayOf(viewW * 0.5f + n[0] * viewW * 0.5f, viewH * 0.5f - n[1] * viewH * 0.5f)
    }
}
