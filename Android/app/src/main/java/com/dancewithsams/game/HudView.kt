package com.dancewithsams.game

import android.content.Context
import android.graphics.*
import android.os.SystemClock
import android.view.MotionEvent
import android.view.View
import kotlin.math.*

/**
 * 1:1 Android port of iPhone OverlayView.swift (v1.5):
 * Multi-touch virtual stick, power/brake slider, bomb/nuke & chaff buttons,
 * rudder hold/slide buttons, heading-up threat radar (with Ghost stealth rings,
 * convoy/ship lanes, nuclear blast/lock rings, survival arena ring, live bombs),
 * pitch ladder, boresight, FPM, ILS landing aids, CCIP bomb pipper,
 * nuclear strike cues & seeker box, KillCam YOU brackets, threats and banners.
 */
class HudView(context: Context, private val host: MainActivity) : View(context) {

    private enum class TouchRole { STICK, THROTTLE, BOMB, RUDDER, NONE }
    private val pointerRoles = HashMap<Int, TouchRole>()
    private val pointerPos = HashMap<Int, PointF>()

    private var bombFlash = 0f
    private var chaffFlash = 0f

    private val ranges = floatArrayOf(3f * 1852f, 5f * 1852f, 10f * 1852f)
    private var rangeIndex = 1
    private var rangeFrom = 5f * 1852f
    private var rangeStartMs = 0L

    private val cGreen = Color.argb(255, 89, 255, 115)
    private val cAmber = Color.argb(255, 255, 191, 51)
    private val cRed = Color.argb(255, 255, 69, 51)
    private val cBlue = Color.argb(255, 89, 191, 255)
    private val cOrange = Color.argb(255, 255, 153, 51)
    private val cWhite = Color.WHITE
    private val cDim = Color.argb(140, 255, 255, 255)
    private val cPanel = Color.argb(140, 8, 18, 23)

    private val paint = Paint()
    private val textPaint = Paint().apply {
        typeface = Typeface.create(Typeface.MONOSPACE, Typeface.BOLD)
    }
    private val dashEffect = DashPathEffect(floatArrayOf(4f, 3f), 0f)
    private val dashEffectLong = DashPathEffect(floatArrayOf(6f, 5f), 0f)
    private val blitPaint = Paint().apply { isFilterBitmap = false; isAntiAlias = false }

    private var lowBmp: Bitmap? = null
    private var lowCanvas: Canvas? = null

    private var virtW = 800f
    private var virtH = 390f
    private var scaleToScreen = 1f

    private var stickCx = 0f; private var stickCy = 0f; private var stickR = 58f
    private val throttleRc = RectF()
    private var bombCx = 0f; private var bombCy = 0f; private var bombR = 32f
    private var chaffCx = 0f; private var chaffCy = 0f; private var chaffR = 24f
    private var radarCx = 0f; private var radarCy = 0f; private var radarR = 68f
    private val rudderLRc = RectF(); private val rudderRRc = RectF()
    private val viewRc = RectF(); private val pauseRc = RectF()

    var snapshot: Snapshot? = null

    fun cycleRange() {
        rangeFrom = currentRadarRange()
        rangeStartMs = SystemClock.uptimeMillis()
        rangeIndex = (rangeIndex + 1) % ranges.size
    }

    fun flashBomb() { bombFlash = 1f }
    fun flashChaff() { chaffFlash = 1f }

    fun releaseAllTouches() {
        pointerRoles.clear()
        pointerPos.clear()
        host.stickX = 0f; host.stickY = 0f; host.stickHeld = false; host.rudder = 0f
    }

    private fun currentRadarRange(): Float {
        val t = ((SystemClock.uptimeMillis() - rangeStartMs) / 200f).coerceIn(0f, 1f)
        val e = t * t * (3f - 2f * t)
        return rangeFrom + (ranges[rangeIndex] - rangeFrom) * e
    }

    private fun computeLayout(w: Float, h: Float) {
        val safeL = host.safeInsetLeft / scaleToScreen
        val safeR = host.safeInsetRight / scaleToScreen
        val safeB = host.safeInsetBottom / scaleToScreen
        val l = max(safeL, 14f) + 4f
        val r = w - max(safeR, 14f) - 4f
        val b = h - max(safeB, 14f) - 6f
        val k = (h / 390f).coerceIn(1f, 1.5f)
        stickR = 58f * k; bombR = 32f * k; radarR = 68f * k; chaffR = 24f * k
        val tw = 42f * k
        stickCx = l + stickR + 12f; stickCy = b - stickR - 8f
        throttleRc.set(r - tw, b - 210f * k, r, b)
        radarCx = r - tw - 22f - radarR; radarCy = b - radarR
        if (host.bombLeft) {
            bombCx = stickCx
            bombCy = stickCy - stickR - 22f - bombR
        } else {
            bombCx = radarCx + radarR - bombR
            bombCy = radarCy - radarR - 12f - bombR
        }
        val sign = if (host.bombLeft) 1f else -1f
        chaffCx = bombCx + sign * (bombR + 22f * k + chaffR)
        chaffCy = bombCy
        val rw = 46f * k; val rh = 40f * k
        val ry = bombCy - bombR - 10f - rh
        rudderLRc.set(bombCx - rw - 3f, ry, bombCx - 3f, ry + rh)
        rudderRRc.set(bombCx + 3f, ry, bombCx + 3f + rw, ry + rh)
        pauseRc.set(r - 40f, 10f, r, 42f)
        viewRc.set(pauseRc.left - 62f, 10f, pauseRc.left - 8f, 42f)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (host.screen != Screen.PLAYING || host.settingsOpen || host.trophiesOpen) return false
        host.inputController.touched()
        val action = event.actionMasked
        val idx = event.actionIndex
        val id = event.getPointerId(idx)
        val isSurvival = snapshot?.survival == true

        fun toVirt(x: Float, y: Float) = PointF(x / scaleToScreen, y / scaleToScreen)

        when (action) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                val p = toVirt(event.getX(idx), event.getY(idx))
                pointerPos[id] = p
                var role = TouchRole.NONE
                val rudUnion = RectF(rudderLRc.left - 8f, rudderLRc.top - 4f, rudderRRc.right + 8f, rudderRRc.bottom + 4f)
                when {
                    RectF(pauseRc.left - 8f, pauseRc.top - 8f, pauseRc.right + 8f, pauseRc.bottom + 8f).contains(p.x, p.y) -> host.pauseGame()
                    RectF(viewRc.left - 4f, viewRc.top - 8f, viewRc.right + 4f, viewRc.bottom + 8f).contains(p.x, p.y) -> host.toggleFirstPerson()
                    rudUnion.contains(p.x, p.y) -> role = TouchRole.RUDDER
                    !isSurvival && hypot(p.x - chaffCx, p.y - chaffCy) < chaffR + 6f -> {
                        role = TouchRole.BOMB; NativeEngine.releaseChaff(); chaffFlash = 1f
                    }
                    !isSurvival && hypot(p.x - bombCx, p.y - bombCy) < bombR + 10f -> {
                        role = TouchRole.BOMB; NativeEngine.dropBomb(); bombFlash = 1f
                    }
                    RectF(throttleRc.left - 14f, throttleRc.top - 16f, throttleRc.right + 14f, throttleRc.bottom + 16f).contains(p.x, p.y) -> {
                        role = TouchRole.THROTTLE; setThrottle(p.y)
                    }
                    hypot(p.x - stickCx, p.y - stickCy) < stickR * 1.45f && !pointerRoles.containsValue(TouchRole.STICK) -> {
                        role = TouchRole.STICK; setStick(p.x, p.y)
                    }
                    hypot(p.x - radarCx, p.y - radarCy) < radarR -> cycleRange()
                }
                pointerRoles[id] = role
                updateRudder()
            }
            MotionEvent.ACTION_MOVE -> {
                for (i in 0 until event.pointerCount) {
                    val pid = event.getPointerId(i)
                    val p = toVirt(event.getX(i), event.getY(i))
                    pointerPos[pid] = p
                    when (pointerRoles[pid]) {
                        TouchRole.STICK -> setStick(p.x, p.y)
                        TouchRole.THROTTLE -> setThrottle(p.y)
                        else -> {}
                    }
                }
                updateRudder()
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                val removed = pointerRoles.remove(id)
                pointerPos.remove(id)
                if (removed == TouchRole.STICK) {
                    host.stickX = 0f; host.stickY = 0f; host.stickHeld = false
                }
                updateRudder()
            }
            MotionEvent.ACTION_CANCEL -> releaseAllTouches()
        }
        return true
    }

    private fun setStick(px: Float, py: Float) {
        var vx = (px - stickCx) / stickR
        var vy = (py - stickCy) / stickR
        val l = hypot(vx, vy)
        if (l > 1f) { vx /= l; vy /= l }
        if (l < 0.08f) { vx = 0f; vy = 0f }
        host.stickX = vx; host.stickY = vy; host.stickHeld = true
    }

    private fun setThrottle(py: Float) {
        host.throttle = ((throttleRc.bottom - 6f - py) / (throttleRc.height() - 12f)).coerceIn(0f, 1f)
    }

    private fun updateRudder() {
        if (host.inputController.style != ControlStyle.TOUCH) return
        var v = 0f
        for ((pid, role) in pointerRoles) {
            if (role == TouchRole.RUDDER) {
                val p = pointerPos[pid] ?: continue
                v += if (p.x < bombCx) -1f else 1f
            }
        }
        host.rudder = if (v < 0f) -1f else if (v > 0f) 1f else 0f
    }

    override fun onDraw(canvas: Canvas) {
        val snap = snapshot ?: return
        if (!snap.valid) return
        val scr = host.screen
        if (scr != Screen.PLAYING && scr != Screen.PAUSED && scr != Screen.REPLAY && scr != Screen.KILLCAM) return
        if (width <= 0 || height <= 0) return

        scaleToScreen = max(1f, height / 390f)
        virtW = width / scaleToScreen
        virtH = height / scaleToScreen
        computeLayout(virtW, virtH)

        if (host.sharp) {
            canvas.save()
            canvas.scale(scaleToScreen, scaleToScreen)
            drawHudContent(canvas, snap, true)
            canvas.restore()
        } else {
            val lw = max(1, virtW.roundToInt())
            val lh = max(1, virtH.roundToInt())
            if (lowBmp == null || lowBmp!!.width != lw || lowBmp!!.height != lh) {
                lowBmp?.recycle()
                lowBmp = Bitmap.createBitmap(lw, lh, Bitmap.Config.ARGB_8888)
                lowCanvas = Canvas(lowBmp!!)
            }
            val lc = lowCanvas!!
            lc.drawColor(Color.TRANSPARENT, PorterDuff.Mode.CLEAR)
            drawHudContent(lc, snap, false)
            canvas.drawBitmap(lowBmp!!, null, Rect(0, 0, width, height), blitPaint)
        }
    }

    private fun drawHudContent(c: Canvas, s: Snapshot, sharp: Boolean) {
        paint.isAntiAlias = sharp
        textPaint.isAntiAlias = sharp
        textPaint.isSubpixelText = sharp

        if (host.screen == Screen.REPLAY) {
            drawReplayLabels(c, s)
            return
        }
        if (host.screen == Screen.KILLCAM) {
            drawKillLabels(c, s)
            return
        }
        if (s.jetAlive) {
            drawSymbology(c, s)
            drawThreats(c, s)
        }
        drawRadar(c, s)
        drawControls(c, s)
        drawBanners(c, s)
    }

    private fun drawText(c: Canvas, str: String, x: Float, y: Float, col: Int, size: Float = 11f, align: Float = 0f, back: Boolean = false) {
        if (str.isEmpty()) return
        textPaint.textSize = size
        val tw = textPaint.measureText(str)
        val fm = textPaint.fontMetrics
        val th = fm.descent - fm.ascent
        val ox = (x - tw * align).roundToInt().toFloat()
        val oy = (y - th * 0.5f).roundToInt().toFloat()
        val baseline = oy - fm.ascent
        if (back) {
            paint.style = Paint.Style.FILL
            paint.color = cPanel
            c.drawRect(ox - 5f, oy - 2f, ox + tw + 5f, oy + th + 2f, paint)
        } else {
            textPaint.color = Color.argb(153, 0, 0, 0)
            c.drawText(str, ox + 1f, baseline + 1f, textPaint)
        }
        textPaint.color = col
        c.drawText(str, ox, baseline, textPaint)
    }

    private fun drawPoly(c: Canvas, pts: FloatArray, col: Int, width: Float = 1f, effect: PathEffect? = null) {
        paint.style = Paint.Style.STROKE
        paint.color = col
        paint.strokeWidth = width
        paint.pathEffect = effect
        val path = Path()
        path.moveTo(pts[0], pts[1])
        var i = 2
        while (i + 1 < pts.size) {
            path.lineTo(pts[i], pts[i + 1])
            i += 2
        }
        c.drawPath(path, paint)
        paint.pathEffect = null
    }

    private fun screenPt(ndc: FloatArray): FloatArray =
        floatArrayOf(virtW * 0.5f + ndc[0] * virtW * 0.5f, virtH * 0.5f - ndc[1] * virtH * 0.5f)

    private fun inBounds(p: FloatArray, dx: Float, dy: Float): Boolean =
        p[0] >= dx && p[0] <= virtW - dx && p[1] >= dy && p[1] <= virtH - dy

    private fun drawKillLabels(c: Canvas, s: Snapshot) {
        if (!s.killCamValid) return
        val p = s.project(s.killCamJetX, s.killCamJetY, s.killCamJetZ, virtW, virtH) ?: return
        val distCam = sqrt((s.killCamJetX - s.camX).pow(2) + (s.killCamJetY - s.camY).pow(2) + (s.killCamJetZ - s.camZ).pow(2))
        val size = (9000f / max(distCam, 1f)).coerceIn(9f, 60f)
        val corner = 5f
        for ((dx, dy) in arrayOf(-1f to -1f, 1f to -1f, -1f to 1f, 1f to 1f)) {
            val qx = p[0] + dx * size; val qy = p[1] + dy * size
            drawPoly(c, floatArrayOf(qx - dx * corner, qy, qx, qy, qx, qy - dy * corner), cGreen, 1f)
        }
        drawText(c, "YOU", p[0], p[1] - size - 9f, cGreen, 10f, 0.5f)
        drawText(c, "%.1f NM".format(s.killCamAwayM / 1852f), p[0], p[1] + size + 9f, cGreen, 10f, 0.5f)
    }

    private fun drawReplayLabels(c: Canvas, s: Snapshot) {
        fun crossMark(px: Float, py: Float, col: Int) {
            drawPoly(c, floatArrayOf(px - 5, py - 5, px + 5, py + 5), col, 2f)
            drawPoly(c, floatArrayOf(px + 5, py - 5, px - 5, py + 5), col, 2f)
        }
        for (i in 0 until s.gunEntries) {
            val o = s.gunOffset + i * 5
            val p = s.project(s.f[o], s.f[o + 1], s.f[o + 2], virtW, virtH) ?: continue
            if (s.f[o + 4] > 0.5f) drawText(c, "CIWS", p[0], p[1], cOrange, 9f, 0.5f) else crossMark(p[0], p[1], cDim)
        }
        for (i in 0 until s.samEntries) {
            val o = s.samOffset + i * 6
            val p = s.project(s.f[o], s.f[o + 1], s.f[o + 2], virtW, virtH) ?: continue
            val up = s.f[o + 5] > 0.5f
            drawText(c, "SAM", p[0], p[1] - 11f, if (up) cRed else cDim, 10f, 0.5f)
            if (up) {
                paint.style = Paint.Style.STROKE; paint.color = cRed; paint.strokeWidth = 1f
                c.drawCircle(p[0], p[1], 4f, paint)
            } else crossMark(p[0], p[1], cDim)
        }
        for (i in 0 until s.tgtEntries) {
            val o = s.tgtOffset + i * 12
            val p = s.project(s.f[o], s.f[o + 1], s.f[o + 2], virtW, virtH) ?: continue
            if (s.f[o + 5] > 0.5f) {
                paint.style = Paint.Style.STROKE; paint.color = cAmber; paint.strokeWidth = 2f
                c.drawRect(p[0] - 6f, p[1] - 6f, p[0] + 6f, p[1] + 6f, paint)
            } else crossMark(p[0], p[1], cAmber)
        }
        if (!s.survival) {
            s.project(0f, 25f, 14000f, virtW, virtH)?.let { drawText(c, "BASE", it[0], it[1], cBlue, 11f, 0.5f) }
        }
        if (s.replayJetValid) {
            s.project(s.replayJetX, s.replayJetY, s.replayJetZ, virtW, virtH)?.let {
                drawText(c, "${(s.replayJetSpeed * 1.944f).toInt()} KT  ${(s.replayJetY * 3.281f).toInt()} FT", it[0] + 16f, it[1] - 14f, cWhite, 11f)
            }
        }
        if (s.replayNote.isNotEmpty()) {
            drawText(c, s.replayNote, virtW * 0.5f, virtH - 92f, cWhite, 14f, 0.5f, true)
        }
    }

    private fun drawSymbology(c: Canvas, s: Snapshot) {
        val cx = virtW * 0.5f; val cy = virtH * 0.5f
        val fp = host.firstPerson
        if (fp) drawLadder(c, s)

        s.ndcDir(s.fwdX, s.fwdY, s.fwdZ)?.let {
            val p = screenPt(it)
            drawPoly(c, floatArrayOf(p[0] - 9, p[1], p[0] - 3, p[1] + 4, p[0], p[1], p[0] + 3, p[1] + 4, p[0] + 9, p[1]), cGreen)
        }
        if (fp) {
            s.ndcDir(s.velX, s.velY, s.velZ)?.let {
                val p = screenPt(it)
                paint.style = Paint.Style.STROKE; paint.color = cGreen; paint.strokeWidth = 1f
                c.drawCircle(p[0], p[1], 5f, paint)
                drawPoly(c, floatArrayOf(p[0] - 13, p[1], p[0] - 5, p[1]), cGreen)
                drawPoly(c, floatArrayOf(p[0] + 5, p[1], p[0] + 13, p[1]), cGreen)
                drawPoly(c, floatArrayOf(p[0], p[1] - 5, p[0], p[1] - 11), cGreen)
            }
        }

        val dx = min(virtW * 0.13f, 132f)
        drawText(c, "%3d".format((s.speed * 1.944f).toInt()), cx - dx, cy, if (s.stalled) cRed else cGreen, 15f, 1f, true)
        drawText(c, "KTS", cx - dx, cy - 17f, cDim, 9f, 1f)
        drawText(c, "G %.1f".format(s.shownG), cx - dx, cy + 19f, cGreen, 11f, 1f)
        val aglFt = s.agl * 3.281f
        drawText(c, "${(s.jetY * 3.281f).toInt()}", cx + dx, cy, cGreen, 15f, 0f, true)
        drawText(c, "ALT FT", cx + dx, cy - 17f, cDim, 9f)
        drawText(c, "R ${aglFt.toInt()}", cx + dx, cy + 19f, if (aglFt < 500f) cAmber else cGreen, 11f)

        // Heading tape
        val hdg = s.heading * 180f / PI.toFloat()
        val hy = 26f
        val compass = arrayOf("N", "3", "6", "E", "12", "15", "S", "21", "24", "W", "30", "33")
        var k = -40
        while (k <= 40) {
            val deg = (hdg / 10f).roundToInt() * 10f + k
            val x = cx + (deg - hdg) * 2.6f
            val d = (deg.toInt() % 360 + 360) % 360
            drawPoly(c, floatArrayOf(x, hy, x, hy + if (d % 30 == 0) 7f else 4f), cGreen)
            if (d % 30 == 0) drawText(c, compass[d / 30], x, hy - 8f, cGreen, 10f, 0.5f)
            k += 10
        }
        drawPoly(c, floatArrayOf(cx - 4, hy + 14, cx, hy + 9, cx + 4, hy + 14), cAmber)

        if (s.hp < 100f) drawText(c, "DMG ${(100f - s.hp).toInt()}%", cx - dx, cy + 34f, if (s.hp < 60f) cRed else cAmber, 11f, 1f)
        if (s.hasBay) {
            val up = s.bay > 0f
            val col = if (up) (if (((s.time * 8f).toInt() % 2) == 0) cRed else cWhite) else cGreen
            drawText(c, if (up) "BAY OPEN" else "STEALTH", cx - dx, cy + if (s.hp < 100f) 49f else 34f, col, 11f, 1f)
        }

        // Friendly base
        val toBase = hypot(0f - s.jetX, 14000f - s.jetZ)
        if (!s.onGround && !s.survival && (s.needsBase || toBase < 9000f)) {
            val p = s.project(0f, 33f, 14000f, virtW, virtH)
            if (p != null && inBounds(p, 30f, 45f)) {
                drawPoly(c, floatArrayOf(p[0] - 9, p[1] - 14, p[0] + 9, p[1] - 14, p[0], p[1] - 5, p[0] - 9, p[1] - 14), cBlue, 2f)
                drawText(c, "BASE %.1f".format(toBase / 1852f), p[0], p[1] - 23f, cBlue, 11f, 0.5f)
            } else if (s.needsBase) {
                drawEdgeArrow(c, s, 0f, 33f, 14000f, cBlue, "BASE")
            }
        }
        if (s.showGuides) drawLandingAids(c, s)
        if (s.hasApproach && s.approachText.isNotEmpty()) {
            drawText(c, s.approachText, cx, virtH - 46f, if (s.approachGood) cGreen else cAmber, 13f, 0.5f, true)
        }

        // Targets (movers first)
        val aliveTargets = (0 until s.tgtEntries)
            .filter { s.f[s.tgtOffset + it * 12 + 5] > 0.5f }
            .sortedByDescending { if (s.f[s.tgtOffset + it * 12 + 4] > 0.5f) 1 else 0 }

        var shown = false
        val hidden = ArrayList<FloatArray>()
        val labels = ArrayList<FloatArray>()
        for (i in aliveTargets) {
            val o = s.tgtOffset + i * 12
            val tx = s.f[o]; val ty = s.f[o + 1] + s.f[o + 3]; val tz = s.f[o + 2]
            val moving = s.f[o + 4] > 0.5f
            val kind = s.f[o + 6].toInt() // 0 other, 1 ship, 2 plant
            val yaw = s.f[o + 7]
            val strike = (kind == 2)
            val p = s.project(tx, ty, tz, virtW, virtH)
            if (p != null && inBounds(p, 30f, 45f)) {
                val distCam = sqrt((tx - s.camX).pow(2) + (ty - s.camY).pow(2) + (tz - s.camZ).pow(2))
                val r = (26000f / max(distCam, 1f)).coerceIn(9f, 40f)
                paint.style = Paint.Style.STROKE
                paint.color = if (strike) cRed else cAmber
                paint.strokeWidth = if (strike) 2f else 1f
                c.drawRect(p[0] - r, p[1] - r, p[0] + r, p[1] + r, paint)
                if (moving) {
                    val q = s.project(tx + sin(yaw) * 120f, ty, tz - cos(yaw) * 120f, virtW, virtH)
                    if (q != null) {
                        val l = max(hypot(q[0] - p[0], q[1] - p[1]), 0.01f)
                        val ux = (q[0] - p[0]) / l; val uy = (q[1] - p[1]) / l
                        val off = r / max(abs(ux), abs(uy)) + 4f
                        val bx = p[0] + ux * off; val by = p[1] + uy * off
                        val tri = Path().apply {
                            moveTo(bx + ux * 9f, by + uy * 9f)
                            lineTo(bx - uy * 6f, by + ux * 6f)
                            lineTo(bx + uy * 6f, by - ux * 6f)
                            close()
                        }
                        paint.style = Paint.Style.FILL; paint.color = cAmber
                        c.drawPath(tri, paint)
                    }
                }
                if (labels.all { hypot(it[0] - p[0], it[1] - p[1]) > 26f }) {
                    labels.add(p)
                    val nm = hypot(tx - s.jetX, tz - s.jetZ) / 1852f
                    val prefix = when {
                        strike -> "STRIKE TARGET "
                        moving -> if (kind == 1) "SHIP " else "CONVOY "
                        else -> ""
                    }
                    drawText(c, "$prefix%.1f".format(nm), p[0], p[1] + r + if (moving) 17f else 9f, if (strike) cRed else cAmber, 11f, 0.5f)
                }
                shown = true
            } else {
                hidden.add(floatArrayOf(tx, ty, tz))
            }
        }

        // Urgent off-screen mover or nearest hidden target
        val movers = aliveTargets
            .filter { s.f[s.tgtOffset + it * 12 + 4] > 0.5f }
            .sortedBy { s.f[s.tgtOffset + it * 12 + 8] }
        var urgentDrawn = false
        if (movers.isNotEmpty()) {
            val mo = s.tgtOffset + movers[0] * 12
            val left = s.f[mo + 8]
            if (left < 60f && hidden.any { hypot(it[0] - s.f[mo], it[2] - s.f[mo + 2]) < 1f }) {
                drawEdgeArrow(c, s, s.f[mo], s.f[mo + 1], s.f[mo + 2], cRed, "DEST IN %.1f".format(s.f[mo + 9] / 1852f))
                urgentDrawn = true
            }
        }
        if (!urgentDrawn && !shown && hidden.isNotEmpty()) {
            val best = hidden.minBy { sqrt((it[0] - s.jetX).pow(2) + (it[1] - s.jetY).pow(2) + (it[2] - s.jetZ).pow(2)) }
            drawEdgeArrow(c, s, best[0], best[1], best[2], if (s.strikeOn) cRed else cAmber, if (s.strikeOn) "STRIKE" else "TGT")
        }

        // Mover destinations within 7 km
        for (mi in movers) {
            val mo = s.tgtOffset + mi * 12
            val dxM = s.f[mo + 10]; val dzM = s.f[mo + 11]
            if (hypot(dxM - s.jetX, dzM - s.jetZ) >= 7000f) continue
            val p = s.project(dxM, 60f, dzM, virtW, virtH)
            if (p != null && inBounds(p, 30f, 45f)) {
                drawPoly(c, floatArrayOf(p[0] - 5, p[1] - 9, p[0] + 5, p[1] - 9, p[0], p[1], p[0] - 5, p[1] - 9), cWhite)
                drawText(c, "DEST", p[0], p[1] - 16f, cWhite, 9f, 0.5f)
            }
        }

        // Egress
        if (s.egress && s.outcome < 0) {
            val p = s.project(s.exitX, s.exitY, s.exitZ, virtW, virtH)
            if (p != null && inBounds(p, 30f, 45f)) {
                drawPoly(c, floatArrayOf(p[0] - 9, p[1], p[0], p[1] - 9, p[0] + 9, p[1]), cAmber, 2f)
                drawPoly(c, floatArrayOf(p[0] - 9, p[1] + 7, p[0], p[1] - 2, p[0] + 9, p[1] + 7), cAmber, 2f)
                drawText(c, "EXIT %.1f".format(s.exitDistNm), p[0], p[1] - 18f, cAmber, 11f, 0.5f)
            } else {
                drawEdgeArrow(c, s, s.exitX, s.exitY, s.exitZ, cAmber, "EXIT")
            }
            drawText(c, "EGRESS %03d  %.1f NM".format(s.exitDegrees, s.exitDistNm), cx, virtH - 24f, cAmber, 13f, 0.5f, true)
        }

        drawStrikeCues(c, s)

        // Bomb fall line and pipper
        if (s.hasImpact && (s.hasBombLock || s.gear < 0.5f)) {
            s.project(s.impX, s.impY, s.impZ, virtW, virtH)?.let { p ->
                s.ndcDir(s.velX, s.velY, s.velZ)?.let { vn ->
                    val vp = screenPt(vn)
                    drawPoly(c, floatArrayOf(vp[0], vp[1], p[0], p[1]), Color.argb(128, 89, 255, 115))
                }
                val hot = s.hasBombLock
                val col = if (hot) (if (s.bombBlocked) cAmber else cRed) else cGreen
                paint.style = Paint.Style.STROKE; paint.color = col; paint.strokeWidth = if (hot) 2f else 1f
                c.drawCircle(p[0], p[1], 12f, paint)
                paint.style = Paint.Style.FILL
                c.drawRect(p[0] - 1f, p[1] - 1f, p[0] + 2f, p[1] + 2f, paint)
                if (hot) {
                    s.project(s.lockX, s.lockY, s.lockZ, virtW, virtH)?.let { q ->
                        drawPoly(c, floatArrayOf(p[0], p[1], q[0], q[1]), cRed, 1f, dashEffect)
                        drawPoly(c, floatArrayOf(q[0], q[1] - 9, q[0] + 9, q[1], q[0], q[1] + 9, q[0] - 9, q[1], q[0], q[1] - 9), cRed, 2f)
                    }
                    drawText(c, if (s.bombBlocked) "BLOCKED - GO STEEPER" else "RELEASE", p[0], p[1] + 22f, col, 13f, 0.5f)
                }
            }
        }
    }

    private fun drawStrikeCues(c: Canvas, s: Snapshot) {
        if (s.outcome >= 0 || !s.hasStrikeTarget) return
        val x = virtW * 0.5f; val y = virtH - 24f
        val d = hypot(s.strikeTargetX - s.jetX, s.strikeTargetZ - s.jetZ)
        fun nm(m: Float) = "%.1f NM".format(m / 1852f)
        val blink = ((s.time * 5f).toInt() % 2) == 0

        if (s.strikeCue >= 0) {
            when (s.strikeCue) {
                0 -> drawText(c, "LOCK RANGE ${nm(s.lockRange)}  -  NOW ${nm(d)}", x, y, cAmber, 13f, 0.5f, true)
                1 -> drawText(c, "POINT AT THE TARGET TO LOCK", x, y, cAmber, 13f, 0.5f, true)
                2 -> drawText(c, "LOCKING", x, y, cGreen, 14f, 0.5f, true)
                3 -> drawText(c, "LOCK  -  FIRE", x, y, if (blink) cRed else cWhite, 18f, 0.5f, true)
                4 -> drawText(c, "TOO CLOSE  -  TURN AWAY", x, y, cRed, 13f, 0.5f, true)
            }
            drawSeekerBox(c, s)
        } else if (s.fuse >= 0f) {
            val safe = d > 8400f
            val msg = (if (safe) "KEEP GOING" else "RUN") +
                "  -  BLAST IN ${ceil(s.fuse).toInt()}  -  ${nm(d)} OF ${nm(8400f)}"
            drawText(c, msg, x, y, if (safe) cGreen else (if (blink) cRed else cWhite), 14f, 0.5f, true)
        } else if (s.hasShock) {
            val msg = "SHOCKWAVE %.1f BEHIND  -  ".format(s.shockGapNm) +
                if (s.shockLeftM > 0f) "SAFE IN ${nm(s.shockLeftM)}" else "CLEAR"
            drawText(c, msg, x, y - 22f, if (s.shockLeftM > 0f) (if (blink) cRed else cWhite) else cGreen, 13f, 0.5f, true)
        }
    }

    private fun drawSeekerBox(c: Canvas, s: Snapshot) {
        val k = s.seeker
        if (k <= 0f) return
        val q = s.project(s.strikeTargetX, s.strikeTargetY, s.strikeTargetZ, virtW, virtH) ?: return
        val noseNdc = s.ndcDir(s.fwdX, s.fwdY, s.fwdZ) ?: return
        val nose = screenPt(noseNdc)
        val locked = k >= 1f
        val ease = k * k * (3f - 2f * k)
        val pulse = if (locked) 2f * sin(s.time * 22f) else 0f
        val cx = nose[0] + (q[0] - nose[0]) * ease
        val cy = nose[1] + (q[1] - nose[1]) * ease

        if (host.firstPerson) {
            val e = 24f - 6f * ease + pulse
            drawPoly(c, floatArrayOf(cx, cy - e, cx + e, cy, cx, cy + e, cx - e, cy, cx, cy - e), if (locked) cRed else cGreen, 2f)
            if (locked) drawText(c, "LOCK", cx, cy - e - 12f, cRed, 13f, 0.5f)
            return
        }
        val r = 74f + (19f - 74f) * ease + pulse
        val turn = (1f - ease) * PI.toFloat()
        val col = if (locked) cRed else (if (((s.time * (6f + 14f * k)).toInt() % 2) == 0) cGreen else cWhite)
        fun at(x: Float, y: Float, a: Float): FloatArray =
            floatArrayOf(cx + x * cos(a) - y * sin(a), cy + x * sin(a) + y * cos(a))
        for (i in 0 until 4) {
            val a = turn + i * PI.toFloat() * 0.5f
            val p0 = at(r, r * 0.45f, a); val p1 = at(r, r, a); val p2 = at(r * 0.45f, r, a)
            drawPoly(c, floatArrayOf(p0[0], p0[1], p1[0], p1[1], p2[0], p2[1]), col, 2f)
        }
        if (locked) {
            drawPoly(c, floatArrayOf(cx, cy - r, cx + r, cy, cx, cy + r, cx - r, cy, cx, cy - r), cRed, 2f)
            drawText(c, "LOCK", cx, cy - r - 12f, cRed, 13f, 0.5f)
        } else {
            val alphaCol = Color.argb(153, Color.red(col), Color.green(col), Color.blue(col))
            drawPoly(c, floatArrayOf(cx, cy, q[0], q[1]), alphaCol, 1f, dashEffect)
        }
    }

    private fun drawLandingAids(c: Canvas, s: Snapshot) {
        val y = 26f; val rw = 28f; val nearZ = 14000f - 1400f; val farZ = 14000f + 1400f
        val q = arrayOf(
            floatArrayOf(-rw, y, nearZ), floatArrayOf(rw, y, nearZ),
            floatArrayOf(rw, y, farZ), floatArrayOf(-rw, y, farZ)
        )
        for (i in 0..3) {
            val a = s.project(q[i][0], q[i][1], q[i][2], virtW, virtH)
            val b = s.project(q[(i + 1) % 4][0], q[(i + 1) % 4][1], q[(i + 1) % 4][2], virtW, virtH)
            if (a != null && b != null) drawPoly(c, floatArrayOf(a[0], a[1], b[0], b[1]), Color.argb(178, 89, 255, 115))
        }
        if (!s.hasIls) return
        val cx = virtW * 0.5f; val cy = virtH * 0.5f
        val v = s.ndcDir(s.velX, s.velY, s.velZ)?.let { screenPt(it) } ?: floatArrayOf(cx, cy)
        val ix = v[0].coerceIn(cx - 50f, cx + 50f)
        val iy = v[1].coerceIn(cy - 40f, cy + 30f)
        val full = 44f; val arm = 52f
        paint.style = Paint.Style.FILL; paint.color = cDim
        for (k in floatArrayOf(-1f, -0.5f, 0.5f, 1f)) {
            c.drawRect(ix + k * full - 1f, iy - 1f, ix + k * full + 1f, iy + 1f, paint)
            c.drawRect(ix - 1f, iy + k * full - 1f, ix + 1f, iy + k * full + 1f, paint)
        }
        if (!host.firstPerson) {
            paint.style = Paint.Style.STROKE; paint.color = cGreen; paint.strokeWidth = 1f
            c.drawCircle(ix, iy, 5f, paint)
        }
        val nx = ix + s.ilsCourse * full; val ny = iy - s.ilsSlope * full
        drawPoly(c, floatArrayOf(nx, iy - arm, nx, iy + arm), cGreen, 2f, if (abs(s.ilsCourse) >= 1f) dashEffectLong else null)
        drawPoly(c, floatArrayOf(ix - arm, ny, ix + arm, ny), cGreen, 2f, if (abs(s.ilsSlope) >= 1f) dashEffectLong else null)
    }

    private fun drawLadder(c: Canvas, s: Snapshot) {
        val cx = virtW * 0.5f; val cy = virtH * 0.5f
        val focal = cy / max(0.1f, s.camTanY)
        val pitch = s.pitchAngle * 180f / PI.toFloat()
        c.save()
        c.clipRect(cx - 125f, 44f, cx + 125f, virtH - 44f)
        c.translate(cx, cy)
        c.rotate(-s.bankAngle * 180f / PI.toFloat())
        var d = -90
        while (d <= 90) {
            val off = d - pitch
            if (abs(off) < 30f) {
                val y = -tan(off * PI.toFloat() / 180f) * focal
                val half = if (d == 0) 110f else if (d % 10 == 0) 62f else 44f
                val gap = 24f
                val tick = if (d == 0) 0f else if (d > 0) 6f else -6f
                for (sign in floatArrayOf(-1f, 1f)) {
                    drawPoly(c, floatArrayOf(sign * gap, y, sign * half, y), cGreen, 1f, if (d < 0) dashEffectLong else null)
                    if (tick != 0f) drawPoly(c, floatArrayOf(sign * half, y, sign * half, y + tick), cGreen)
                    if (d % 10 == 0 && d != 0) drawText(c, "${abs(d)}", sign * (half + 13f), y, cGreen, 10f, 0.5f)
                }
            }
            d += 5
        }
        c.restore()
    }

    private fun drawEdgeArrow(c: Canvas, s: Snapshot, wx: Float, wy: Float, wz: Float, col: Int, label: String) {
        val v = s.rotateByCamInv(wx - s.camX, wy - s.camY, wz - s.camZ)
        var dx = v[0]; var dy = -v[1]
        val l = max(hypot(dx, dy), 0.001f)
        dx /= l; dy /= l
        val r = 105f
        val px = virtW * 0.5f + dx * r; val py = virtH * 0.5f + dy * r
        val nx = -dy; val ny = dx
        val path = Path().apply {
            moveTo(px + dx * 11f, py + dy * 11f)
            lineTo(px + nx * 6f, py + ny * 6f)
            lineTo(px - nx * 6f, py - ny * 6f)
            close()
        }
        paint.style = Paint.Style.FILL; paint.color = col
        c.drawPath(path, paint)
        drawText(c, label, px - dx * 14f, py - dy * 14f, col, 10f, 0.5f)
    }

    private fun drawThreats(c: Canvas, s: Snapshot) {
        for (i in 0 until s.mslEntries) {
            val o = s.mslOffset + i * 7
            val guiding = s.f[o + 3] > 0.5f
            val fooled = s.f[o + 4] > 0.5f
            if (!guiding || fooled) continue
            val mx = s.f[o]; val my = s.f[o + 1]; val mz = s.f[o + 2]
            val tti = s.f[o + 5]
            val homing = s.f[o + 6] > 0.5f
            val dist = sqrt((mx - s.jetX).pow(2) + (my - s.jetY).pow(2) + (mz - s.jetZ).pow(2))
            val on = ((s.time * if (tti < 3.5f) 16f else 7f).toInt() % 2) == 0
            val nm = "%.1f".format(dist / 1852f)
            val p = s.project(mx, my, mz, virtW, virtH)
            if (p != null && inBounds(p, 10f, 30f)) {
                if (on) drawPoly(c, floatArrayOf(p[0], p[1] - 10, p[0] + 10, p[1], p[0], p[1] + 10, p[0] - 10, p[1], p[0], p[1] - 10), cRed, 2f)
                if (homing) {
                    paint.style = Paint.Style.FILL; paint.color = cRed
                    c.drawRect(p[0] - 3f, p[1] - 3f, p[0] + 3f, p[1] + 3f, paint)
                }
                drawText(c, nm, p[0], p[1] + 17f, cRed, 10f, 0.5f)
            } else {
                drawEdgeArrow(c, s, mx, my, mz, cRed, nm)
            }
        }
        for (i in 0 until s.gunEntries) {
            val o = s.gunOffset + i * 5
            if (s.f[o + 3] <= 0.5f) continue
            val gx = s.f[o]; val gy = s.f[o + 1]; val gz = s.f[o + 2]
            if (sqrt((gx - s.camX).pow(2) + (gy - s.camY).pow(2) + (gz - s.camZ).pow(2)) >= 4600f) continue
            val p = s.project(gx, gy + 2.4f, gz, virtW, virtH)
            if (p != null && inBounds(p, 20f, 40f)) {
                drawPoly(c, floatArrayOf(p[0] - 4, p[1] + 3, p[0], p[1] - 4, p[0] + 4, p[1] + 3, p[0] - 4, p[1] + 3), cOrange)
                drawText(c, "CIWS", p[0], p[1] - 11f, cOrange, 9f, 0.5f)
            }
        }
        for (i in 0 until s.samEntries) {
            val o = s.samOffset + i * 6
            val state = s.f[o + 3].toInt()
            if (state == 0 || state == 3) continue
            val sx = s.f[o]; val sy = s.f[o + 1]; val sz = s.f[o + 2]
            if (sqrt((sx - s.camX).pow(2) + (sy - s.camY).pow(2) + (sz - s.camZ).pow(2)) >= 9000f) continue
            s.project(sx, sy + 9f, sz, virtW, virtH)?.let { p ->
                paint.style = Paint.Style.STROKE; paint.color = Color.argb(204, 255, 69, 51); paint.strokeWidth = 1f
                c.drawRect(p[0] - 5f, p[1] - 5f, p[0] + 5f, p[1] + 5f, paint)
                drawText(c, "SAM", p[0], p[1] - 12f, cRed, 9f, 0.5f)
            }
        }
    }

    private fun drawRadar(c: Canvas, s: Snapshot) {
        val cx = radarCx; val cy = radarCy; val r = radarR
        val range = currentRadarRange(); val scale = r / range
        val clipCircle = Path().apply { addCircle(cx, cy, r, Path.Direction.CW) }

        paint.style = Paint.Style.FILL; paint.color = Color.argb(199, 3, 23, 13)
        c.drawCircle(cx, cy, r, paint)
        paint.style = Paint.Style.STROKE; paint.color = Color.argb(115, 89, 255, 115); paint.strokeWidth = 1f
        c.drawCircle(cx, cy, r, paint)
        c.drawCircle(cx, cy, r * 0.5f, paint)

        val h = s.heading
        val cosH = cos(h); val sinH = sin(h)
        fun plotRaw(wx: Float, wz: Float): Pair<Float, Float> {
            val dx = wx - s.jetX; val dz = wz - s.jetZ
            return (cx + (dx * cosH + dz * sinH) * scale) to (cy + (-dx * sinH + dz * cosH) * scale)
        }
        fun plot(wx: Float, wz: Float): Triple<Float, Float, Boolean> {
            val dx = wx - s.jetX; val dz = wz - s.jetZ
            var x = (dx * cosH + dz * sinH) * scale
            var y = (-dx * sinH + dz * cosH) * scale
            val l = hypot(x, y); val lim = r - 7f
            val inside = l <= lim
            if (!inside) { x *= lim / l; y *= lim / l }
            return Triple(cx + x, cy + y, inside)
        }

        val (nx, ny, _) = plot(s.jetX, s.jetZ - 90000f)
        drawText(c, "N", nx, ny, cDim, 9f, 0.5f)

        val blink = ((s.time * 6f).toInt() % 2) == 0
        if (s.egress && s.outcome < 0) {
            val (ex, ey, _) = plot(s.exitX, s.exitZ)
            drawPoly(c, floatArrayOf(cx, cy, ex, ey), Color.argb(153, 255, 191, 51))
            drawText(c, "E", ex, ey, cAmber, 12f, 0.5f)
        }

        // Ghost radar visibility rings
        if (s.hasBay) {
            c.save()
            c.clipPath(clipCircle)
            paint.style = Paint.Style.STROKE
            paint.strokeWidth = 1f
            paint.color = if (s.bay > 0f) Color.argb(128, 255, 69, 51) else Color.argb(90, 89, 255, 115)
            val qr = 9000f * s.visibility * scale
            for (i in 0 until s.samEntries) {
                val o = s.samOffset + i * 6
                val state = s.f[o + 3].toInt()
                if (state == 3 || s.f[o + 4] <= 0.5f) continue
                val (ax, ay) = plotRaw(s.f[o], s.f[o + 2])
                c.drawCircle(ax, ay, qr, paint)
            }
            c.restore()
        }

        for (i in 0 until s.samEntries) {
            val o = s.samOffset + i * 6
            val state = s.f[o + 3].toInt()
            if (state == 3 || s.f[o + 4] <= 0.5f) continue
            val (px, py, inside) = plot(s.f[o], s.f[o + 2])
            val col = if (state == 0) cGreen else if (state == 1) cAmber else cRed
            if (state != 0 && inside) {
                paint.style = Paint.Style.STROKE; paint.color = col; paint.strokeWidth = 1f
                c.drawCircle(px, py, 8f, paint)
            }
            drawText(c, "S", px, py, col, 11f, 0.5f)
        }
        for (i in 0 until s.gunEntries) {
            val o = s.gunOffset + i * 5
            if (s.f[o + 3] <= 0.5f) continue
            val (px, py, inside) = plot(s.f[o], s.f[o + 2])
            if (inside) {
                paint.style = Paint.Style.FILL; paint.color = Color.argb(255, 255, 140, 26)
                c.drawRect(px - 1f, py - 3f, px + 2f, py + 3f, paint)
            }
        }

        // Remaining mover lanes + destination dot
        var li = s.laneOffset
        val laneEnd = s.laneOffset + s.moverLaneFloats
        while (li + 3 < laneEnd && li + 3 < s.f.size) {
            val urgent = s.f[li] > 0.5f
            val count = s.f[li + 1].toInt()
            val endX = s.f[li + 2]; val endZ = s.f[li + 3]
            li += 4
            val col = if (urgent) cRed else Color.argb(102, 255, 255, 255)
            var lastX = 0f; var lastY = 0f; var hasLast = false
            for (k in 0 until count) {
                if (li + 1 >= s.f.size) break
                val (px, py, inside) = plot(s.f[li], s.f[li + 1])
                li += 2
                if (inside && hasLast) drawPoly(c, floatArrayOf(lastX, lastY, px, py), col, 1f)
                hasLast = inside; lastX = px; lastY = py
            }
            val (epx, epy, epIn) = plot(endX, endZ)
            if (epIn) {
                paint.style = Paint.Style.FILL; paint.color = if (urgent) cRed else cWhite
                c.drawCircle(epx, epy, 2.5f, paint)
            }
        }

        // Primary targets
        for (i in 0 until s.tgtEntries) {
            val o = s.tgtOffset + i * 12
            if (s.f[o + 5] <= 0.5f) continue
            val moving = s.f[o + 4] > 0.5f
            val kind = s.f[o + 6].toInt()
            val yaw = s.f[o + 7]
            val (px, py, _) = plot(s.f[o], s.f[o + 2])
            if (kind == 2) {
                c.save()
                c.clipPath(clipCircle)
                val (ax, ay) = plotRaw(s.f[o], s.f[o + 2])
                paint.style = Paint.Style.STROKE; paint.strokeWidth = 1f; paint.color = cRed; paint.pathEffect = null
                c.drawCircle(ax, ay, 8400f * scale, paint)
                if (s.bombsLeft > 0) {
                    paint.color = cAmber; paint.pathEffect = dashEffect
                    c.drawCircle(ax, ay, s.lockRange * scale, paint)
                    paint.pathEffect = null
                }
                c.restore()
                paint.style = Paint.Style.FILL; paint.color = cRed
                c.drawRect(px - 4f, py - 4f, px + 4f, py + 4f, paint)
            } else if (moving) {
                val a = yaw - h
                val ux = sin(a); val uy = -cos(a)
                drawPoly(c, floatArrayOf(
                    px + ux * 6f, py + uy * 6f,
                    px - ux * 4f - uy * 4f, py - uy * 4f + ux * 4f,
                    px - ux * 4f + uy * 4f, py - uy * 4f - ux * 4f,
                    px + ux * 6f, py + uy * 6f
                ), cAmber, 1f)
            } else {
                paint.style = Paint.Style.STROKE; paint.color = cAmber; paint.strokeWidth = 1f
                c.drawRect(px - 3f, py - 3f, px + 3f, py + 3f, paint)
            }
        }

        // Survival arena circle or Airbase runway
        if (s.survival) {
            c.save()
            c.clipPath(clipCircle)
            val (ax, ay) = plotRaw(0f, 0f)
            paint.style = Paint.Style.STROKE; paint.color = cBlue; paint.strokeWidth = 1f
            c.drawCircle(ax, ay, 9500f * scale, paint)
            c.restore()
        } else {
            val (bx, by, _) = plot(0f, 14000f)
            val way = s.landingDir
            val ux = sinH * way; val uy = cosH * way
            val len = max(10f, 1400f * scale)
            val tipX = bx + ux * len; val tipY = by + uy * len
            drawPoly(c, floatArrayOf(bx - ux * len, by - uy * len, tipX, tipY), cBlue, 2f)
            drawPoly(c, floatArrayOf(tipX - ux * 6f - uy * 5f, tipY - uy * 6f + ux * 5f, tipX, tipY, tipX - ux * 6f + uy * 5f, tipY - uy * 6f - ux * 5f), cBlue, 2f)
        }

        drawText(c, "${(ranges[rangeIndex] / 1852f).toInt()} NM", cx, cy + r * 0.5f + 8f, cDim, 9f, 0.5f)

        for (i in 0 until s.mslEntries) {
            val o = s.mslOffset + i * 7
            val guiding = s.f[o + 3] > 0.5f; val fooled = s.f[o + 4] > 0.5f
            val (px, py, _) = plot(s.f[o], s.f[o + 2])
            if (guiding && !fooled) drawPoly(c, floatArrayOf(px, py, cx, cy), cRed)
            paint.style = Paint.Style.FILL
            paint.color = if (guiding) (if (blink) cRed else cWhite) else cDim
            c.drawRect(px - 2f, py - 2f, px + 3f, py + 3f, paint)
        }
        paint.style = Paint.Style.FILL; paint.color = cWhite
        for (i in 0 until s.bombEntries) {
            val o = s.bombOffset + i * 3
            val (px, py, _) = plot(s.f[o], s.f[o + 2])
            c.drawRect(px.roundToInt() - 1f, py.roundToInt() - 1f, px.roundToInt() + 2f, py.roundToInt() + 2f, paint)
        }
        drawPoly(c, floatArrayOf(cx, cy - 5f, cx + 4f, cy + 4f, cx - 4f, cy + 4f, cx, cy - 5f), cWhite)
    }

    private fun drawControls(c: Canvas, s: Snapshot) {
        // Power / speedbrake slider
        val t = throttleRc; val v = host.throttle
        paint.style = Paint.Style.FILL; paint.color = cPanel
        c.drawRect(t, paint)
        val ix = t.left + 6f; val iy = t.top + 6f; val iw = t.width() - 12f; val ih = t.height() - 12f
        val ab = 0.8f; val bz = 0.12f; val braking = v < bz
        val seg = 16; val sh = ih / seg
        for (k in 0 until seg) {
            val f = (k + 0.5f) / seg
            val lit = f <= v || (braking && f < bz)
            paint.color = when {
                f < bz -> Color.argb(if (braking) 255 else 90, 89, 191, 255)
                lit -> if (f > ab) cAmber else cGreen
                else -> Color.argb(33, 255, 255, 255)
            }
            val topY = iy + ih - (k + 1) * sh + 1f
            c.drawRect(ix, topY, ix + iw, topY + sh - 2f, paint)
        }
        if (!braking) drawText(c, "BRK", t.centerX(), iy + ih - bz * ih * 0.5f, cWhite, 10f, 0.5f)
        val ky = iy + ih - v * ih
        paint.color = cWhite
        c.drawRect(t.left - 3f, ky - 4f, t.right + 3f, ky + 4f, paint)
        paint.style = Paint.Style.STROKE; paint.color = cDim; paint.strokeWidth = 1f
        c.drawRect(t, paint)
        drawText(c, if (braking) "BRAKE" else if (v > ab) "BURNER" else "PWR",
            t.centerX(), t.top - 10f, if (braking) cBlue else if (v > ab) cAmber else cWhite, 10f, 0.5f)

        if (s.survival) {
            val sx = stickCx - stickR; val sy = 20f
            val best = host.board.entries.firstOrNull()?.score ?: 0
            val sec = max(0, s.survived.toInt())
            drawText(c, "%d:%02d".format(sec / 60, sec % 60), sx, sy, cWhite, 18f)
            drawText(c, "WAVE ${max(1, s.wave)}", sx + 62f, sy + 1f, cAmber, 12f)
            drawText(c, "SCORE ${s.score}", sx, sy + 19f, if (s.score > best) cGreen else cWhite, 12f)
            if (best > 0) drawText(c, "BEST $best", sx, sy + 34f, cDim, 10f)
        } else {
            // Fuel bar
            val fl = s.fuel; val low = fl < 0.25f
            val fc = if (fl < 0.1f) cRed else if (low) cAmber else cGreen
            val fr = RectF(stickCx - stickR + 34f, 16f, stickCx - stickR + 146f, 30f)
            drawText(c, "FUEL", fr.left - 6f, fr.centerY(), if (low) fc else cWhite, 11f, 1f)
            paint.style = Paint.Style.FILL; paint.color = cPanel; c.drawRect(fr, paint)
            if (!low || ((s.time * 3f).toInt() % 2) == 0) {
                paint.color = fc
                c.drawRect(fr.left + 2f, fr.top + 2f, fr.left + 2f + (fr.width() - 4f) * fl, fr.bottom - 2f, paint)
            }
            val mx = fr.left + 2f + (fr.width() - 4f) * 0.25f
            drawPoly(c, floatArrayOf(mx, fr.top, mx, fr.bottom), cWhite)
            paint.style = Paint.Style.STROKE; paint.color = cDim; c.drawRect(fr, paint)

            // Moving targets left to go
            if (s.outcome < 0) {
                val movers = (0 until s.tgtEntries)
                    .filter { s.f[s.tgtOffset + it * 12 + 5] > 0.5f && s.f[s.tgtOffset + it * 12 + 4] > 0.5f }
                    .sortedBy { s.f[s.tgtOffset + it * 12 + 8] }
                movers.forEachIndexed { n, idx ->
                    val mo = s.tgtOffset + idx * 12
                    val left = s.f[mo + 8]
                    val kind = s.f[mo + 6].toInt()
                    val nmStr = "%.1f".format(s.f[mo + 9] / 1852f)
                    val col = when {
                        left < 60f -> if (left < 30f && ((s.time * 4f).toInt() % 2) == 0) cWhite else cRed
                        n == 0 -> cAmber
                        else -> cDim
                    }
                    val lbl = (if (kind == 1) "SHIP " else "CONVOY ") + nmStr + " NM" + if (n == 0) " TO GO" else ""
                    drawText(c, lbl, fr.left, fr.bottom + 14f + n * 16f, col, 12f)
                }
            }
        }

        val style = host.inputController.style
        if (style == ControlStyle.TOUCH) {
            paint.style = Paint.Style.FILL; paint.color = cPanel; c.drawCircle(stickCx, stickCy, stickR, paint)
            paint.style = Paint.Style.STROKE; paint.color = cDim; c.drawCircle(stickCx, stickCy, stickR, paint)
            drawPoly(c, floatArrayOf(stickCx - stickR, stickCy, stickCx + stickR, stickCy), Color.argb(51, 255, 255, 255))
            drawPoly(c, floatArrayOf(stickCx, stickCy - stickR, stickCx, stickCy + stickR), Color.argb(51, 255, 255, 255))
            var sx = host.stickX; var sy = host.stickY
            if (host.gyro && !host.stickHeld) {
                sx = s.inputRoll
                sy = s.inputPitch * if (host.invert) -1f else 1f
            }
            paint.style = Paint.Style.FILL
            paint.color = Color.argb(if (host.stickHeld) 242 else 166, 235, 235, 235)
            c.drawCircle(stickCx + sx * stickR * 0.8f, stickCy + sy * stickR * 0.8f, stickR * 0.36f, paint)
        } else {
            drawLegend(c, s, style)
            drawText(c, style.map, radarCx - radarR + 6f, radarCy - radarR + 8f, cDim, 10f, 0.5f)
        }

        if (!s.survival) {
            chaffFlash = max(0f, chaffFlash - 0.08f)
            paint.style = Paint.Style.FILL
            paint.color = if (s.chaffLeft == 0) cPanel else Color.argb(((0.5f + chaffFlash * 0.5f) * 255).toInt(), 89, 191, 255)
            c.drawCircle(chaffCx, chaffCy, chaffR, paint)
            paint.style = Paint.Style.STROKE; paint.color = Color.argb(204, 255, 255, 255); c.drawCircle(chaffCx, chaffCy, chaffR, paint)
            drawText(c, "CHAFF", chaffCx, chaffCy - 6f, cWhite, 10f, 0.5f)
            drawText(c, "x${s.chaffLeft}", chaffCx, chaffCy + 7f, cWhite, 11f, 0.5f)

            bombFlash = max(0f, bombFlash - 0.08f)
            paint.style = Paint.Style.FILL
            paint.color = if (s.bombsLeft == 0) cPanel else Color.argb(((0.6f + bombFlash * 0.4f) * 255).toInt(), 255, 69, 51)
            c.drawCircle(bombCx, bombCy, bombR, paint)
            paint.style = Paint.Style.STROKE; paint.color = Color.argb(204, 255, 255, 255); c.drawCircle(bombCx, bombCy, bombR, paint)
            drawText(c, if (s.strikeOn) "NUKE" else "BOMB", bombCx, bombCy - 7f, cWhite, 12f, 0.5f)
            drawText(c, "x${s.bombsLeft}", bombCx, bombCy + 8f, cWhite, 12f, 0.5f)

            if (style != ControlStyle.TOUCH) {
                drawText(c, style.chaff, chaffCx, chaffCy - chaffR - 8f, cWhite, 10f, 0.5f)
                drawText(c, style.bomb, bombCx, bombCy - bombR - 8f, cWhite, 10f, 0.5f)
            }
        }

        if (style == ControlStyle.TOUCH) {
            for ((rc, dir) in listOf(rudderLRc to -1f, rudderRRc to 1f)) {
                val on = host.rudder == dir
                val fg = if (on) Color.BLACK else cWhite
                paint.style = Paint.Style.FILL; paint.color = if (on) cGreen else cPanel; c.drawRect(rc, paint)
                paint.style = Paint.Style.STROKE; paint.color = cDim; c.drawRect(rc, paint)
                paint.style = Paint.Style.FILL; paint.color = fg
                val y = rc.centerY() - 5f
                val tri = Path().apply {
                    moveTo(rc.centerX() + dir * 9f, y)
                    lineTo(rc.centerX() - dir * 6f, y - 7f)
                    lineTo(rc.centerX() - dir * 6f, y + 7f)
                    close()
                }
                c.drawPath(tri, paint)
                drawText(c, "RUD", rc.centerX(), rc.bottom - 9f, fg, 9f, 0.5f)
            }
        }

        for ((rc, lbl) in listOf(viewRc to (if (host.firstPerson) "CHASE" else "PILOT"), pauseRc to "II")) {
            paint.style = Paint.Style.FILL; paint.color = cPanel; c.drawRect(rc, paint)
            paint.style = Paint.Style.STROKE; paint.color = cDim; c.drawRect(rc, paint)
            drawText(c, lbl, rc.centerX(), rc.centerY(), cWhite, 11f, 0.5f)
        }
    }

    private fun drawLegend(c: Canvas, s: Snapshot, style: ControlStyle) {
        val r = 26f
        val cx = stickCx - stickR + r; val cy = stickCy + stickR - r - 10f
        paint.style = Paint.Style.FILL; paint.color = cPanel; c.drawRect(cx - r, cy - r, cx + r, cy + r, paint)
        paint.style = Paint.Style.STROKE; paint.color = cDim; c.drawRect(cx - r, cy - r, cx + r, cy + r, paint)
        drawPoly(c, floatArrayOf(cx - r, cy, cx + r, cy), Color.argb(51, 255, 255, 255))
        drawPoly(c, floatArrayOf(cx, cy - r, cx, cy + r), Color.argb(51, 255, 255, 255))
        paint.style = Paint.Style.FILL; paint.color = cWhite
        c.drawRect(cx + host.stickX * (r - 4f) - 3f, cy + host.stickY * (r - 4f) - 3f, cx + host.stickX * (r - 4f) + 3f, cy + host.stickY * (r - 4f) + 3f, paint)
        c.drawRect(cx + host.rudder * (r - 4f) - 2f, cy + r + 3f, cx + host.rudder * (r - 4f) + 2f, cy + r + 9f, paint)
        if (s.time >= 14f) return
        val rows = ArrayList<Pair<String, String>>()
        rows.add(style.steer to "FLY")
        rows.add(style.power to "POWER")
        rows.add("${style.rudderL} / ${style.rudderR}" to "RUDDER")
        if (!s.survival) {
            rows.add(style.bomb to "BOMB")
            rows.add(style.chaff to "CHAFF")
        }
        rows.add(style.map to "MAP RANGE")
        rows.add(style.camera to "CAMERA")
        rows.add(style.pause to "PAUSE")
        val x = cx - r; val top = cy - r - 18f - rows.size * 15f
        paint.color = cPanel; c.drawRect(x, top - 6f, x + 168f, top + rows.size * 15f + 6f, paint)
        rows.forEachIndexed { i, (k, v) ->
            val y = top + i * 15f + 7f
            drawText(c, k, x + 82f, y, cWhite, 10f, 1f)
            drawText(c, v, x + 92f, y, cGreen, 10f)
        }
    }

    private fun drawBanners(c: Canvas, s: Snapshot) {
        val x = virtW * 0.5f
        val blink = ((s.time * 5f).toInt() % 2) == 0

        if (s.survival && s.countdown > 0f && s.outcome < 0) {
            drawText(c, "ENEMIES FIRE IN", x, 124f, cWhite, 13f, 0.5f, true)
            drawText(c, "${ceil(s.countdown).toInt()}", x, 158f, if (s.countdown < 3f) cRed else cAmber, 44f, 0.5f)
        }
        if (s.message.isNotEmpty()) {
            drawText(c, s.message, x, 92f, cWhite, 14f, 0.5f, true)
        }
        if (!s.jetAlive || s.outcome >= 0) return

        val news = s.time - s.updatedAt
        if (news < 7f && s.bombsLeft > 0) {
            val on = news > 1.6f || ((news * 6f).toInt() % 2) == 0
            if (on) drawText(c, "MISSION UPDATE", x, 96f, cRed, 24f, 0.5f, true)
            if (news > 0.8f) drawText(c, "NEW TARGET FOUND - HEAVY SAM DEFENCES", x, 122f, cWhite, 13f, 0.5f, true)
            if (news > 1.8f) drawText(c, "ONE NUCLEAR MISSILE: LOCK ON, FIRE, THEN RUN", x, 142f, cWhite, 13f, 0.5f, true)
        }

        if (s.stall > 0.25f) {
            drawText(c, if (s.stalled) "STALL - EASE OFF, ADD POWER" else "SLOW",
                x, virtH * 0.66f, if (s.stalled) cRed else cAmber, 14f, 0.5f, true)
        }
        val y = 62f
        when {
            s.servicing -> drawText(c, "BOMBS ${s.bombsLeft}/${s.fullLoad}   CHAFF ${s.chaffLeft}/${s.chaffLoad}   REPAIR ${s.hp.toInt()}%   FUEL ${(s.fuel * 100f).toInt()}%",
                x, y, cBlue, 14f, 0.5f, true)
            s.groundWarning && blink -> drawText(c, "PULL UP", x, y, cRed, 20f, 0.5f, true)
            s.inboundCount > 0 -> {
                val txt = if (s.inboundCount > 1) "${s.inboundCount} MISSILES - NEAREST ${s.closestClock} O'CLOCK"
                else "MISSILE ${s.closestClock} O'CLOCK"
                drawText(c, txt, x, y, if (blink) cRed else cWhite, 14f, 0.5f, true)
            }
            s.radarLocked -> drawText(c, "RADAR LOCK", x, y, cAmber, 12f, 0.5f, true)
        }
    }
}
