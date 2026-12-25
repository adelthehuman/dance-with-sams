package com.dancewithsams.game

import android.content.Context
import android.graphics.*
import android.os.SystemClock
import android.view.MotionEvent
import android.view.View
import kotlin.math.*

/**
 * 1:1 Android port of iPhone OverlayView.swift:
 * Multi-touch virtual stick, power/brake slider, bomb & chaff buttons (left or right),
 * rudder hold/slide buttons, heading-up threat radar (tap to cycle 3/5/10 NM),
 * pitch ladder, boresight, FPM, ILS landing aids, CCIP bomb pipper, threats and banners.
 * Drawn at 1 pixel per virtual point with nearest-neighbor upscaling in PS1 mode,
 * or full native resolution when Sharper graphics is on.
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

    // Offscreen low-res bitmap for authentic PS1 1px-per-point HUD
    private var lowBmp: Bitmap? = null
    private var lowCanvas: Canvas? = null

    private var virtW = 800f
    private var virtH = 390f
    private var scaleToScreen = 1f

    // Layout in virtual coordinates (matching iPhone OverlayView points)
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
                    hypot(p.x - chaffCx, p.y - chaffCy) < chaffR + 6f -> {
                        role = TouchRole.BOMB; NativeEngine.releaseChaff(); chaffFlash = 1f
                    }
                    hypot(p.x - bombCx, p.y - bombCy) < bombR + 10f -> {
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
        if (scr != Screen.PLAYING && scr != Screen.PAUSED && scr != Screen.REPLAY) return
        if (width <= 0 || height <= 0) return

        // Virtual height ~390 pt (iPhone landscape logical height)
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

    private fun drawReplayLabels(c: Canvas, s: Snapshot) {
        fun crossMark(px: Float, py: Float, col: Int) {
            drawPoly(c, floatArrayOf(px - 5, py - 5, px + 5, py + 5), col, 2f)
            drawPoly(c, floatArrayOf(px + 5, py - 5, px - 5, py + 5), col, 2f)
        }
        for (i in 0 until s.gunEntries) {
            val o = s.gunOffset + i * 5
            val p = s.project(s.f[o], s.f[o + 1], s.f[o + 2], virtW, virtH) ?: continue
            if (s.f[o + 4] > 0.5f) drawText(c, "AA", p[0], p[1], cOrange, 9f, 0.5f) else crossMark(p[0], p[1], cDim)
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
            val o = s.tgtOffset + i * 6
            val p = s.project(s.f[o], s.f[o + 1], s.f[o + 2], virtW, virtH) ?: continue
            if (s.f[o + 5] > 0.5f) {
                paint.style = Paint.Style.STROKE; paint.color = cAmber; paint.strokeWidth = 2f
                c.drawRect(p[0] - 6f, p[1] - 6f, p[0] + 6f, p[1] + 6f, paint)
            } else crossMark(p[0], p[1], cAmber)
        }
        s.project(0f, 25f, 14000f, virtW, virtH)?.let { drawText(c, "BASE", it[0], it[1], cBlue, 11f, 0.5f) }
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

        // Friendly base
        val toBase = hypot(0f - s.jetX, 14000f - s.jetZ)
        if (!s.onGround && (s.needsBase || toBase < 9000f)) {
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

        // Targets
        var shown = false
        var nearestHidden: FloatArray? = null
        var nearestHiddenDist = Float.MAX_VALUE
        val labels = ArrayList<FloatArray>()
        for (i in 0 until s.tgtEntries) {
            val o = s.tgtOffset + i * 6
            if (s.f[o + 5] <= 0.5f) continue
            val tx = s.f[o]; val ty = s.f[o + 1] + s.f[o + 3]; val tz = s.f[o + 2]
            val moving = s.f[o + 4] > 0.5f
            val p = s.project(tx, ty, tz, virtW, virtH)
            if (p != null && inBounds(p, 30f, 45f)) {
                val distCam = sqrt((tx - s.camX).pow(2) + (ty - s.camY).pow(2) + (tz - s.camZ).pow(2))
                val r = (26000f / max(distCam, 1f)).coerceIn(9f, 40f)
                paint.style = Paint.Style.STROKE; paint.color = cAmber; paint.strokeWidth = 1f
                c.drawRect(p[0] - r, p[1] - r, p[0] + r, p[1] + r, paint)
                if (labels.all { hypot(it[0] - p[0], it[1] - p[1]) > 26f }) {
                    labels.add(p)
                    val nm = hypot(tx - s.jetX, tz - s.jetZ) / 1852f
                    drawText(c, "%.1f".format(nm) + if (moving) " MOVING" else "", p[0], p[1] + r + 9f, cAmber, 11f, 0.5f)
                }
                shown = true
            } else {
                val dj = sqrt((tx - s.jetX).pow(2) + (ty - s.jetY).pow(2) + (tz - s.jetZ).pow(2))
                if (dj < nearestHiddenDist) { nearestHiddenDist = dj; nearestHidden = floatArrayOf(tx, ty, tz) }
            }
        }
        if (!shown && nearestHidden != null) {
            drawEdgeArrow(c, s, nearestHidden[0], nearestHidden[1], nearestHidden[2], cAmber, "TGT")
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

        // Bomb fall line and pipper
        if (s.hasImpact && (s.hasBombLock || (!s.egress && !s.hasIls))) {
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
            val o = s.mslOffset + i * 6
            val guiding = s.f[o + 3] > 0.5f
            val fooled = s.f[o + 4] > 0.5f
            if (!guiding || fooled) continue
            val mx = s.f[o]; val my = s.f[o + 1]; val mz = s.f[o + 2]
            val tti = s.f[o + 5]
            val dist = sqrt((mx - s.jetX).pow(2) + (my - s.jetY).pow(2) + (mz - s.jetZ).pow(2))
            val on = ((s.time * if (tti < 3.5f) 16f else 7f).toInt() % 2) == 0
            val nm = "%.1f".format(dist / 1852f)
            val p = s.project(mx, my, mz, virtW, virtH)
            if (p != null && inBounds(p, 10f, 30f)) {
                if (on) drawPoly(c, floatArrayOf(p[0], p[1] - 10, p[0] + 10, p[1], p[0], p[1] + 10, p[0] - 10, p[1], p[0], p[1] - 10), cRed, 2f)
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
                drawText(c, "AA", p[0], p[1] - 11f, cOrange, 9f, 0.5f)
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

        paint.style = Paint.Style.FILL; paint.color = Color.argb(199, 3, 23, 13)
        c.drawCircle(cx, cy, r, paint)
        paint.style = Paint.Style.STROKE; paint.color = Color.argb(115, 89, 255, 115); paint.strokeWidth = 1f
        c.drawCircle(cx, cy, r, paint)
        c.drawCircle(cx, cy, r * 0.5f, paint)

        val h = s.heading
        val cosH = cos(h); val sinH = sin(h)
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
        for (i in 0 until s.tgtEntries) {
            val o = s.tgtOffset + i * 6
            if (s.f[o + 5] <= 0.5f) continue
            val (px, py, _) = plot(s.f[o], s.f[o + 2])
            paint.style = Paint.Style.STROKE; paint.color = cAmber; paint.strokeWidth = 1f
            c.drawRect(px - 3f, py - 3f, px + 3f, py + 3f, paint)
        }

        val (bx, by, _) = plot(0f, 14000f)
        val way = s.landingDir
        val ux = sinH * way; val uy = cosH * way
        val len = max(10f, 1400f * scale)
        val tipX = bx + ux * len; val tipY = by + uy * len
        drawPoly(c, floatArrayOf(bx - ux * len, by - uy * len, tipX, tipY), cBlue, 2f)
        drawPoly(c, floatArrayOf(tipX - ux * 6f - uy * 5f, tipY - uy * 6f + ux * 5f, tipX, tipY, tipX - ux * 6f + uy * 5f, tipY - uy * 6f - ux * 5f), cBlue, 2f)

        drawText(c, "${(ranges[rangeIndex] / 1852f).toInt()} NM", cx, cy + r * 0.5f + 8f, cDim, 9f, 0.5f)

        for (i in 0 until s.mslEntries) {
            val o = s.mslOffset + i * 6
            val guiding = s.f[o + 3] > 0.5f; val fooled = s.f[o + 4] > 0.5f
            val (px, py, _) = plot(s.f[o], s.f[o + 2])
            if (guiding && !fooled) drawPoly(c, floatArrayOf(px, py, cx, cy), cRed)
            paint.style = Paint.Style.FILL
            paint.color = if (guiding) (if (blink) cRed else cWhite) else cDim
            c.drawRect(px - 2f, py - 2f, px + 3f, py + 3f, paint)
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

        val style = host.inputController.style
        if (style == ControlStyle.TOUCH) {
            // Virtual touch stick (exact iPhone look)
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
        }

        // Chaff button
        chaffFlash = max(0f, chaffFlash - 0.08f)
        paint.style = Paint.Style.FILL
        paint.color = if (s.chaffLeft == 0) cPanel else Color.argb(((0.5f + chaffFlash * 0.5f) * 255).toInt(), 89, 191, 255)
        c.drawCircle(chaffCx, chaffCy, chaffR, paint)
        paint.style = Paint.Style.STROKE; paint.color = Color.argb(204, 255, 255, 255); c.drawCircle(chaffCx, chaffCy, chaffR, paint)
        drawText(c, "CHAFF", chaffCx, chaffCy - 6f, cWhite, 10f, 0.5f)
        drawText(c, "x${s.chaffLeft}", chaffCx, chaffCy + 7f, cWhite, 11f, 0.5f)

        // Bomb button
        bombFlash = max(0f, bombFlash - 0.08f)
        paint.style = Paint.Style.FILL
        paint.color = if (s.bombsLeft == 0) cPanel else Color.argb(((0.6f + bombFlash * 0.4f) * 255).toInt(), 255, 69, 51)
        c.drawCircle(bombCx, bombCy, bombR, paint)
        paint.style = Paint.Style.STROKE; paint.color = Color.argb(204, 255, 255, 255); c.drawCircle(bombCx, bombCy, bombR, paint)
        drawText(c, "BOMB", bombCx, bombCy - 7f, cWhite, 12f, 0.5f)
        drawText(c, "x${s.bombsLeft}", bombCx, bombCy + 8f, cWhite, 12f, 0.5f)

        if (style != ControlStyle.TOUCH) {
            drawText(c, style.chaff, chaffCx, chaffCy - chaffR - 8f, cWhite, 10f, 0.5f)
            drawText(c, style.bomb, bombCx, bombCy - bombR - 8f, cWhite, 10f, 0.5f)
            drawText(c, style.map, radarCx - radarR + 6f, radarCy - radarR + 8f, cDim, 10f, 0.5f)
        } else {
            // Rudder touch buttons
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

        // Corner buttons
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
        val rows = listOf(
            style.steer to "FLY", style.power to "POWER", "${style.rudderL} / ${style.rudderR}" to "RUDDER",
            style.bomb to "BOMB", style.chaff to "CHAFF", style.map to "MAP RANGE", style.camera to "CAMERA", style.pause to "PAUSE"
        )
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
        if (s.message.isNotEmpty()) drawText(c, s.message, x, 92f, cWhite, 14f, 0.5f, true)
        if (!s.jetAlive || s.outcome >= 0) return
        if (s.stall > 0.25f) {
            drawText(c, if (s.stalled) "STALL - EASE OFF, ADD POWER" else "SLOW", x, virtH * 0.66f, if (s.stalled) cRed else cAmber, 14f, 0.5f, true)
        }
        val y = 62f
        when {
            s.servicing -> drawText(c, "BOMBS ${s.bombsLeft}/8   CHAFF ${s.chaffLeft}/3   REPAIR ${s.hp.toInt()}%   FUEL ${(s.fuel * 100).toInt()}%", x, y, cBlue, 14f, 0.5f, true)
            s.groundWarning && blink -> drawText(c, "PULL UP", x, y, cRed, 20f, 0.5f, true)
            s.inboundCount > 0 -> {
                val msg = if (s.inboundCount > 1) "${s.inboundCount} MISSILES - NEAREST ${s.closestClock} O'CLOCK" else "MISSILE ${s.closestClock} O'CLOCK"
                drawText(c, msg, x, y, if (blink) cRed else cWhite, 14f, 0.5f, true)
            }
            s.radarLocked -> drawText(c, "RADAR LOCK", x, y, cAmber, 12f, 0.5f, true)
        }
    }
}
