package com.dancewithsams.game

import android.content.Context
import android.graphics.*
import android.view.MotionEvent
import android.view.ScaleGestureDetector
import android.view.View
import kotlin.math.*

/**
 * 1:1 Android port of App.swift, SurvivalViews.swift & Replay.swift UI panels (v1.5):
 * Loading screen, Main Menu + Survival card + Hangar jet picker, animated Mission Title,
 * Pause card, Debrief card, KillCam film bars, Initials entry, Top-10 Survival Scores,
 * Settings modal, Trophies modal, and Replay controls with summary & action buttons.
 */
class UiOverlay(context: Context, private val host: MainActivity) : View(context) {

    private data class HitItem(val rect: RectF, val action: (() -> Unit)?, val isSlider: Boolean = false)
    private val hits = ArrayList<HitItem>()

    private val cCream = Color.rgb(245, 237, 217)
    private val cInk = Color.rgb(18, 33, 51)
    private val cAccent = Color.rgb(217, 222, 228)
    private val cBronze = Color.rgb(217, 140, 84)
    private val cSilver = Color.rgb(204, 214, 224)
    private val cGold = Color.rgb(255, 204, 64)

    private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val monoPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        typeface = Typeface.create(Typeface.MONOSPACE, Typeface.BOLD)
    }
    private val blackPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        typeface = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD)
    }
    private val blackItalicPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        typeface = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD_ITALIC)
    }

    private val logoBmp: Bitmap? = BitmapFactory.decodeResource(resources, R.drawable.logo)
    private val launchLogoBmp: Bitmap? = BitmapFactory.decodeResource(resources, R.drawable.launch_logo)

    private var uiScale = 1f
    private val replaySliderScreen = RectF()
    private var scrubbing = false
    private var dragging = false
    private var lastX = 0f
    private var lastY = 0f

    var snapshot: Snapshot? = null

    private val scaleDetector = ScaleGestureDetector(context, object : ScaleGestureDetector.SimpleOnScaleGestureListener() {
        override fun onScale(detector: ScaleGestureDetector): Boolean {
            if (host.screen == Screen.REPLAY) {
                NativeEngine.replayZoom(detector.scaleFactor)
                return true
            }
            return false
        }
    })

    private fun withAlpha(col: Int, a: Float): Int =
        Color.argb((a.coerceIn(0f, 1f) * 255f).toInt(), Color.red(col), Color.green(col), Color.blue(col))

    private fun medalColor(m: Medal): Int = when (m) {
        Medal.NONE -> withAlpha(cCream, 0.45f)
        Medal.BRONZE -> cBronze
        Medal.SILVER -> cSilver
        Medal.GOLD -> cGold
    }

    private fun formatClock(t: Float): String {
        val sec = max(0, t.toInt())
        return "%d:%02d".format(sec / 60, sec % 60)
    }

    override fun onTouchEvent(event: MotionEvent): Boolean {
        val scr = host.screen
        if (scr == Screen.PLAYING && !host.settingsOpen && !host.trophiesOpen) return false
        host.inputController.touched()

        if (scr == Screen.REPLAY && !host.settingsOpen && !host.trophiesOpen) {
            scaleDetector.onTouchEvent(event)
            if (scaleDetector.isInProgress) {
                dragging = false
                scrubbing = false
                return true
            }
        }

        val px = event.x; val py = event.y
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                for (i in hits.indices.reversed()) {
                    val h = hits[i]
                    if (h.rect.contains(px, py)) {
                        if (h.isSlider && scr == Screen.REPLAY) {
                            scrubbing = true
                            scrubAt(px)
                            return true
                        }
                        h.action?.invoke()
                        invalidate()
                        return true
                    }
                }
                if (scr == Screen.REPLAY) {
                    dragging = true
                    lastX = px; lastY = py
                    return true
                }
                return true
            }
            MotionEvent.ACTION_MOVE -> {
                if (scrubbing && scr == Screen.REPLAY) {
                    scrubAt(px)
                    return true
                }
                if (dragging && scr == Screen.REPLAY && event.pointerCount == 1) {
                    NativeEngine.replayDrag(px - lastX, py - lastY)
                    lastX = px; lastY = py
                    return true
                }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                scrubbing = false
                dragging = false
            }
        }
        return true
    }

    private fun scrubAt(px: Float) {
        val snap = snapshot ?: return
        val u = ((px - replaySliderScreen.left) / max(1f, replaySliderScreen.width())).coerceIn(0f, 1f)
        NativeEngine.replayScrub(u * snap.replayLength)
    }

    override fun onDraw(canvas: Canvas) {
        hits.clear()
        val scr = host.screen
        if (scr == Screen.PLAYING && !host.settingsOpen && !host.trophiesOpen) return
        if (width <= 0 || height <= 0) return

        uiScale = max(1f, min(height / 400f, width / 740f))
        val virtW = width / uiScale
        val virtH = height / uiScale

        canvas.save()
        canvas.scale(uiScale, uiScale)

        when (scr) {
            Screen.PLAYING -> {}
            Screen.TITLE -> drawMissionTitle(canvas, virtW, virtH)
            Screen.MENU -> if (host.loading) drawLoading(canvas, virtW, virtH) else drawMenu(canvas, virtW, virtH)
            Screen.PAUSED -> drawPaused(canvas, virtW, virtH)
            Screen.DEBRIEF -> drawDebrief(canvas, virtW, virtH)
            Screen.KILLCAM -> drawKillCam(canvas, virtW, virtH)
            Screen.INITIALS -> drawInitials(canvas, virtW, virtH)
            Screen.SCORES -> drawScores(canvas, virtW, virtH)
            Screen.REPLAY -> drawReplay(canvas, virtW, virtH)
        }

        if (host.settingsOpen) {
            hits.clear()
            drawSettings(canvas, virtW, virtH)
        } else if (host.trophiesOpen) {
            hits.clear()
            drawTrophies(canvas, virtW, virtH)
        }

        canvas.restore()
    }

    private fun drawFocusRing(c: Canvas, x: Float, y: Float, w: Float, h: Float, active: Boolean) {
        if (!active) return
        paint.style = Paint.Style.STROKE
        paint.color = Color.WHITE
        paint.strokeWidth = 2f
        c.drawRect(x - 4f, y - 4f, x + w + 4f, y + h + 4f, paint)
    }

    private fun drawLockIcon(c: Canvas, cx: Float, cy: Float, col: Int, open: Boolean = false) {
        paint.style = Paint.Style.FILL; paint.color = col
        c.drawRect(cx - 4f, cy - 0.5f, cx + 4f, cy + 5.5f, paint)
        paint.style = Paint.Style.STROKE; paint.strokeWidth = 1.4f
        c.drawOval(
            (if (open) cx + 2.5f else cx) - 2.6f, cy - 5f,
            (if (open) cx + 2.5f else cx) + 2.6f, cy + 1f, paint
        )
    }

    private fun drawText(
        c: Canvas, str: String, x: Float, y: Float, col: Int, size: Float,
        align: Float = 0f, black: Boolean = false, italic: Boolean = false, spaced: Boolean = false
    ) {
        if (str.isEmpty()) return
        val s = if (spaced) str.toCharArray().joinToString(" ") else str
        val p = if (black) (if (italic) blackItalicPaint else blackPaint) else monoPaint
        p.textSize = size
        p.color = col
        p.isFakeBoldText = black
        val tw = p.measureText(s)
        val fm = p.fontMetrics
        val th = fm.descent - fm.ascent
        val ox = x - tw * align
        val baseline = y - th * 0.5f - fm.ascent
        c.drawText(s, ox, baseline, p)
    }

    private fun drawButton(
        c: Canvas, label: String, x: Float, y: Float, w: Float, h: Float,
        primary: Boolean = false, disabled: Boolean = false, selected: Boolean = false,
        fontSize: Float = 15f, item: MenuItem = MenuItem.NONE, opacity: Float = 1f,
        onClick: (() -> Unit)? = null
    ) {
        val cur = host.cursor
        val focused = (item != MenuItem.NONE && item == cur)
        val lit = selected || (if (cur == MenuItem.NONE) primary else focused)
        val bgBase = when {
            selected -> cCream
            lit -> cAccent
            else -> withAlpha(cCream, 0.14f)
        }
        val aMul = opacity * if (disabled) 0.35f else 1f
        paint.style = Paint.Style.FILL
        paint.color = withAlpha(bgBase, (Color.alpha(bgBase) / 255f) * aMul)
        c.drawRect(x, y, x + w, y + h, paint)

        val fgBase = if (lit) cInk else cCream
        drawText(c, label, x + w * 0.5f, y + h * 0.5f, withAlpha(fgBase, aMul), fontSize, 0.5f)
        drawFocusRing(c, x, y, w, h, focused)
        if (!disabled && onClick != null) {
            hits.add(HitItem(RectF(x * uiScale, y * uiScale, (x + w) * uiScale, (y + h) * uiScale), onClick))
        }
    }

    private fun drawToggle(
        c: Canvas, title: String, desc: String, x: Float, y: Float, w: Float,
        on: Boolean, disabled: Boolean, item: MenuItem, onClick: () -> Unit
    ) {
        val a = if (disabled) 0.4f else 1f
        drawText(c, title, x, y + 10f, withAlpha(cCream, a), 13f)
        if (desc.isNotEmpty()) drawText(c, desc, x, y + 25f, withAlpha(cCream, 0.7f * a), 10f)
        val sw = 44f; val sh = 24f; val sx = x + w - sw; val sy = y + 5f
        paint.style = Paint.Style.FILL
        paint.color = if (on) withAlpha(Color.rgb(148, 148, 148), a) else withAlpha(Color.WHITE, 0.16f * a)
        c.drawRoundRect(sx, sy, sx + sw, sy + sh, 12f, 12f, paint)
        paint.color = withAlpha(cCream, a)
        c.drawCircle(if (on) sx + sw - 12f else sx + 12f, sy + 12f, 9.5f, paint)
        drawFocusRing(c, x, y, w, 36f, item != MenuItem.NONE && item == host.cursor)
        if (!disabled) {
            hits.add(HitItem(RectF(x * uiScale, y * uiScale, (x + w) * uiScale, (y + 38f) * uiScale), onClick))
        }
    }

    private fun drawStar(c: Canvas, cx: Float, cy: Float, outerR: Float, innerR: Float, col: Int) {
        val path = Path()
        for (i in 0 until 10) {
            val a = -PI.toFloat() * 0.5f + i * PI.toFloat() / 5f
            val r = if (i % 2 == 0) outerR else innerR
            val px = cx + cos(a) * r; val py = cy + sin(a) * r
            if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
        }
        path.close()
        paint.style = Paint.Style.FILL; paint.color = col
        c.drawPath(path, paint)
    }

    private fun drawMedalIcon(c: Canvas, cx: Float, cy: Float, size: Float, m: Medal) {
        val r = size * 0.5f
        paint.style = Paint.Style.FILL
        paint.color = if (m == Medal.NONE) withAlpha(cCream, 0.12f) else medalColor(m)
        c.drawCircle(cx, cy, r, paint)
        drawStar(c, cx, cy, r * 0.62f, r * 0.27f, if (m == Medal.NONE) withAlpha(cCream, 0.25f) else cInk)
    }

    private fun drawTrophyIcon(c: Canvas, cx: Float, cy: Float, t: Trophy, col: Int) {
        paint.color = col; paint.strokeWidth = 1.8f; paint.style = Paint.Style.STROKE
        when (t) {
            Trophy.UNTOUCHED -> {
                val p = Path().apply {
                    moveTo(cx - 7, cy - 8); lineTo(cx + 7, cy - 8); lineTo(cx + 7, cy + 1)
                    lineTo(cx, cy + 9); lineTo(cx - 7, cy + 1); close()
                }
                c.drawPath(p, paint)
            }
            Trophy.DANCER -> {
                val p = Path().apply {
                    moveTo(cx, cy - 8); lineTo(cx + 8, cy); lineTo(cx, cy + 8); lineTo(cx - 8, cy); close()
                }
                c.drawPath(p, paint)
            }
            Trophy.WEASEL -> {
                c.drawCircle(cx, cy, 7f, paint)
                c.drawLine(cx - 10, cy, cx + 10, cy, paint)
                c.drawLine(cx, cy - 10, cx, cy + 10, paint)
            }
            Trophy.BULLSEYE -> {
                c.drawCircle(cx, cy, 8f, paint)
                c.drawCircle(cx, cy, 4f, paint)
                paint.style = Paint.Style.FILL; c.drawCircle(cx, cy, 1.5f, paint)
            }
            Trophy.QUICK -> {
                c.drawCircle(cx, cy + 1, 7f, paint)
                c.drawLine(cx, cy + 1, cx + 4, cy - 3, paint)
                c.drawLine(cx - 3, cy - 8, cx + 3, cy - 8, paint)
            }
            Trophy.LONG_HAUL -> {
                c.drawRect(cx - 5, cy - 8, cx + 4, cy + 8, paint)
                val p = Path().apply { moveTo(cx + 4, cy - 4); lineTo(cx + 8, cy - 1); lineTo(cx + 8, cy + 6) }
                c.drawPath(p, paint)
            }
            Trophy.BUTTER -> {
                c.drawLine(cx - 9, cy + 7, cx + 9, cy + 7, paint)
                val p = Path().apply { moveTo(cx - 7, cy - 4); lineTo(cx + 6, cy + 2); lineTo(cx + 2, cy - 4) }
                c.drawPath(p, paint)
            }
            Trophy.ACE -> drawStar(c, cx, cy, 8.5f, 3.8f, col)
        }
    }

    private fun drawLoading(c: Canvas, w: Float, h: Float) {
        paint.style = Paint.Style.FILL; paint.color = cInk
        c.drawRect(0f, 0f, w, h, paint)
        launchLogoBmp?.let { bmp ->
            val s = min(160f / bmp.width, 160f / bmp.height)
            val dw = bmp.width * s; val dh = bmp.height * s
            c.drawBitmap(bmp, null, RectF((w - dw) * 0.5f, (h - dh) * 0.5f, (w + dw) * 0.5f, (h + dh) * 0.5f), paint)
        }
        drawText(c, "LOADING", w * 0.5f, h * 0.5f + 98f, withAlpha(cCream, 0.8f), 12f, 0.5f)
    }

    private fun drawMenu(c: Canvas, w: Float, h: Float) {
        val safeL = host.safeInsetLeft / uiScale
        val safeR = host.safeInsetRight / uiScale
        val cur = host.cursor
        val sideW = 272f + safeL
        paint.style = Paint.Style.FILL; paint.color = withAlpha(cInk, 0.88f)
        c.drawRect(0f, 0f, sideW, h, paint)

        val x = 22f + safeL
        val totalH = 368f
        var y = max(14f, (h - totalH) * 0.5f)

        logoBmp?.let { c.drawBitmap(it, null, RectF(x, y, x + 62f, y + 62f), paint) }
        drawText(c, "DANCE", x + 76f, y + 18f, cCream, 34f, 0f, black = true)
        drawText(c, "WITH SAMS", x + 76f, y + 48f, cAccent, 22f, 0f, black = true)
        y += 72f

        drawButton(c, "<", x, y, 44f, 42f, disabled = host.sortie <= 1) { host.selectSortie(host.sortie - 1) }
        drawText(c, "MISSION ${host.sortie}/${host.finalSortie}", x + 114f, y + 21f, cCream, 15f, 0.5f)
        drawButton(c, ">", x + 184f, y, 44f, 42f, disabled = host.sortie >= host.unlocked) { host.selectSortie(host.sortie + 1) }
        drawFocusRing(c, x, y, 228f, 42f, cur == MenuItem.MISSION)
        y += 50f

        val st = host.currentStage
        var tx = x
        val m = host.medalFor(host.sortie)
        if (m != Medal.NONE) {
            drawMedalIcon(c, x + 13f, y + 15f, 26f, m)
            tx += 36f
        }
        drawText(c, st.name, tx, y + 9f, cCream, 17f, 0f, black = true)
        drawText(c, "${st.map} / ${st.sky}", tx, y + 26f, cAccent, 11f)
        y += 42f

        Difficulty.entries.forEachIndexed { i, d ->
            drawButton(c, d.label, x + i * 58f, y, 54f, 38f, selected = host.difficulty == d, fontSize = 10f) {
                host.selectDifficulty(d)
            }
        }
        drawFocusRing(c, x, y, 228f, 38f, cur == MenuItem.LEVEL)
        y += 46f

        val jetLocked = host.locked(host.airframe)
        drawButton(c, if (jetLocked) "GHOST LOCKED" else "FLY", x, y, 228f, 44f, primary = true,
            item = MenuItem.FLY, opacity = if (jetLocked) 0.45f else 1f) { host.fly() }
        y += 52f

        if (host.inputController.style != ControlStyle.TOUCH) {
            val sty = host.inputController.style
            drawText(c, "${sty.move}: MOVE   ${sty.go}: SELECT", x, y + 5f, withAlpha(cCream, 0.7f), 10f)
            y += 18f
        }

        drawButton(c, "SETTINGS", x, y, 110f, 42f, item = MenuItem.SETTINGS) { host.settingsOpen = true }
        drawButton(c, "TROPHIES", x + 118f, y, 110f, 42f, item = MenuItem.TROPHIES) { host.trophiesOpen = true }
        y += 50f

        val snap = snapshot
        val sams = snap?.samsCount ?: st.sams
        val tgts = snap?.targetsLeft ?: st.targets
        drawText(c, "$sams SAM SITES  $tgts TARGET${if (tgts == 1) "" else "S"}  BEST ${host.best}", x, y + 8f, withAlpha(cCream, 0.8f), 10f)

        // Right column: Survival card (top) + Hangar jet picker (bottom)
        drawSurvivalPanel(c, w - 14f - safeR, 14f)
        drawHangar(c, w - 14f - safeR, h - 14f)
    }

    private fun drawSurvivalPanel(c: Canvas, rx: Float, ry: Float) {
        val bestEntry = host.board.entries.firstOrNull()
        val pw = 284f
        val ph = if (bestEntry != null) 122f else 104f
        val px = rx - pw; val py = ry
        paint.style = Paint.Style.FILL; paint.color = withAlpha(cInk, 0.88f)
        c.drawRect(px, py, px + pw, py + ph, paint)

        val x = px + 12f; val y = py + 18f
        drawText(c, "SURVIVAL", x, y, cCream, 20f, black = true)
        drawText(c, "No bombs, no chaff. Just SAMs and guns.", x, y + 20f, cAccent, 10f)
        val jetLocked = host.locked(host.airframe)
        drawButton(c, "START", x, y + 32f, 128f, 44f, primary = true,
            item = MenuItem.SURVIVAL, opacity = if (jetLocked) 0.45f else 1f) { host.startSurvival() }
        drawButton(c, "SCORES", x + 132f, y + 32f, 128f, 44f, item = MenuItem.SCORES) { host.screen = Screen.SCORES }
        if (bestEntry != null) {
            drawText(c, "BEST  ${bestEntry.name}  ${bestEntry.score}", x, y + 88f, cGold, 11f)
        }
    }

    private fun drawHangar(c: Canvas, rx: Float, by: Float) {
        val k = host.airframe
        val shut = host.locked(k)
        val stealth = (k == Airframe.GHOST)
        val pw = 284f; val ph = 148f
        val px = rx - pw; val py = by - ph
        paint.style = Paint.Style.FILL; paint.color = withAlpha(cInk, 0.88f)
        c.drawRect(px, py, px + pw, py + ph, paint)

        val x = px + 12f; var y = py + 12f
        Airframe.entries.forEachIndexed { i, a ->
            val on = (k == a)
            val isLocked = host.locked(a)
            val bx = x + i * 132f
            drawButton(c, if (isLocked) "  ${a.label}" else a.label, bx, y, 128f, 40f, selected = on, fontSize = 12f) {
                host.selectAirframe(a)
            }
            if (isLocked) drawLockIcon(c, bx + 36f, y + 20f, if (on) cInk else cCream)
        }
        drawFocusRing(c, x, y, 260f, 40f, host.cursor == MenuItem.JET)
        y += 50f

        fun bar(name: String, v: Float, rowY: Float) {
            drawText(c, name, x, rowY + 3f, withAlpha(cCream, 0.8f), 10f)
            paint.style = Paint.Style.FILL; paint.color = withAlpha(cCream, 0.16f)
            c.drawRect(x + 56f, rowY, x + 56f + 66f, rowY + 6f, paint)
            paint.color = cAccent
            c.drawRect(x + 56f, rowY, x + 56f + 66f * v, rowY + 6f, paint)
        }
        bar("ARMOUR", if (stealth) 0.60f else 0.85f, y)
        bar("TURN", if (stealth) 1.00f else 0.79f, y + 14f)
        bar("SPEED", if (stealth) 1.00f else 0.93f, y + 28f)
        bar("STEALTH", if (stealth) 1.00f else 0.05f, y + 42f)

        val bombs = max(host.currentStage.targets, NativeEngine.getAirframeBombs(k.raw, host.difficulty.raw))
        val chaff = NativeEngine.getAirframeChaff(k.raw, host.difficulty.raw)
        drawText(c, "BOMBS $bombs", x + 140f, y + 4f, cCream, 11f)
        drawText(c, "CHAFF $chaff", x + 140f, y + 20f, cCream, 11f)

        val blurb = if (shut) "CLASSIFIED - BEAT MISSION ${host.finalSortie} TO FLY IT" else k.blurb
        drawText(c, blurb, x, y + 66f, if (shut) cCream else cAccent, 9.5f)
    }

    private fun drawMissionTitle(c: Canvas, w: Float, h: Float) {
        val t = host.titleTime
        val lp = (t / 0.45f).coerceIn(0f, 1f).let { 1f - (1f - it) * (1f - it) }
        val wp = ((t - 0.3f) / 0.4f).coerceIn(0f, 1f).let { 1f - (1f - it) * (1f - it) }
        val fade = 1f - ((t - 2.55f) / 0.4f).coerceIn(0f, 1f)

        paint.style = Paint.Style.FILL; paint.color = withAlpha(Color.rgb(5, 10, 18), fade)
        c.drawRect(0f, 0f, w, h, paint)

        val boxW = min(560f, w - 80f)
        val x0 = (w - boxW) * 0.5f
        val cy = h * 0.5f
        val slide = (1f - wp) * 90f

        val heading = if (host.survivalMode) "NO WAY OUT" else "MISSION %02d".format(host.sortie)
        drawText(c, heading, x0 - slide, cy - 34f, withAlpha(cAccent, wp * fade), 18f, spaced = true)
        paint.color = withAlpha(cCream, fade)
        c.drawRect(x0, cy - 14f, x0 + boxW * lp, cy - 12f, paint)

        val st = host.currentStage
        drawText(c, st.name, x0 + slide, cy + 22f, withAlpha(cCream, wp * fade), 52f, black = true, italic = true)
        val tgts = snapshot?.targetsLeft ?: st.targets
        val mid = if (host.survivalMode) "NO BOMBS   NO CHAFF" else "$tgts TARGET${if (tgts == 1) "" else "S"}"
        drawText(c, "${st.map} / ${st.sky}   $mid   ${host.difficulty.label}   ${host.airframe.label}",
            x0, cy + 62f, withAlpha(cCream, 0.75f * wp * fade), 12f)

        hits.add(HitItem(RectF(0f, 0f, width.toFloat(), height.toFloat()), { host.skipTitle() }))
    }

    private fun drawPaused(c: Canvas, w: Float, h: Float) {
        val cw = 272f; val ch = 282f
        val x = (w - cw) * 0.5f; val y = (h - ch) * 0.5f
        paint.style = Paint.Style.FILL; paint.color = withAlpha(cInk, 0.92f)
        c.drawRect(x, y, x + cw, y + ch, paint)

        drawText(c, "PAUSED", w * 0.5f, y + 32f, cCream, 26f, 0.5f, black = true)
        val bx = x + 22f; var by = y + 60f
        drawButton(c, "RESUME", bx, by, 228f, 44f, primary = true, item = MenuItem.RESUME) { host.resumeGame() }; by += 52f
        drawButton(c, "RESTART", bx, by, 228f, 44f, item = MenuItem.RESTART) { host.startMission() }; by += 52f
        drawButton(c, "SETTINGS", bx, by, 228f, 44f, item = MenuItem.SETTINGS) { host.settingsOpen = true }; by += 52f
        drawButton(c, "QUIT TO TITLE", bx, by, 228f, 44f, item = MenuItem.QUIT) { host.toMenu() }; by += 52f
        if (host.inputController.style != ControlStyle.TOUCH) {
            val sty = host.inputController.style
            drawText(c, "${sty.move}: MOVE   ${sty.go}: SELECT", w * 0.5f, by + 6f, withAlpha(cCream, 0.7f), 10f, 0.5f)
        }
    }

    private fun drawDebrief(c: Canvas, w: Float, h: Float) {
        val s = snapshot ?: return
        val won = s.outcome == 0
        val title = when (s.outcome) {
            0 -> if (host.campaignDone) "CAMPAIGN WON" else "MISSION COMPLETE"
            1 -> "SHOT DOWN"
            2 -> "CRASHED"
            4 -> "TARGET GOT THROUGH"
            else -> "LEFT THE AREA"
        }
        val extraH = (host.newTrophies.size + if (host.newJet) 1 else 0) * 20f
        val cw = 540f; val ch = 295f + extraH
        val x = (w - cw) * 0.5f; val y = (h - ch) * 0.5f
        paint.style = Paint.Style.FILL; paint.color = withAlpha(cInk, 0.92f)
        c.drawRect(x, y, x + cw, y + ch, paint)

        drawText(c, title, w * 0.5f, y + 32f, cCream, 26f, 0.5f, black = true)
        val lx = x + 24f; var ly = y + 66f
        drawMedalIcon(c, lx + 20f, ly + 20f, 40f, s.medal)
        drawText(c, s.medal.label, lx + 50f, ly + 11f, medalColor(s.medal), 18f, black = true)
        drawText(c, if (won) "RATING ${s.rating}/100  ${s.difficulty.label}" else "WIN TO EARN A MEDAL",
            lx + 50f, ly + 31f, withAlpha(cCream, 0.8f), 11f)
        ly += 54f

        fun row(a: String, b: String) {
            drawText(c, a, lx, ly, cCream, 13f)
            drawText(c, b, lx + 236f, ly, cAccent, 13f, 1f)
            ly += 22f
        }
        row("TARGETS LEFT", "${s.targetsLeft}")
        row("MISSILES DEFEATED", "${s.evaded}")
        row("SAMS / GUNS KILLED", "${s.samsKilled} / ${s.gunsKilled}")
        row("DAMAGE TAKEN", "${s.damageTaken.toInt()}%")
        row("TIME / PAR", "${formatClock(s.time)} / ${formatClock(s.parTime)}")
        row("SCORE", "${s.score}")
        if (host.newJet) {
            drawLockIcon(c, lx + 8f, ly + 4f, cGold, open = true)
            drawText(c, "NEW JET: GHOST", lx + 24f, ly + 4f, cGold, 12f)
            ly += 20f
        }
        for (t in host.newTrophies) {
            drawTrophyIcon(c, lx + 8f, ly + 4f, t, cGold)
            drawText(c, t.title, lx + 24f, ly + 4f, cGold, 12f)
            ly += 20f
        }

        val rx = lx + 264f; var ry = y + 66f
        if (host.canContinue) {
            drawButton(c, "NEXT MISSION", rx, ry, 228f, 44f, primary = true, item = MenuItem.NEXT) { host.nextSortie() }; ry += 52f
        }
        drawButton(c, if (won) "FLY AGAIN" else "TRY AGAIN", rx, ry, 228f, 44f,
            primary = !won || host.campaignDone, item = MenuItem.AGAIN) { host.startMission() }; ry += 52f
        drawButton(c, "REPLAY", rx, ry, 228f, 44f, item = MenuItem.REPLAY) { host.openReplay() }; ry += 52f
        drawButton(c, "TITLE SCREEN", rx, ry, 228f, 44f, item = MenuItem.QUIT) { host.toMenu() }; ry += 52f
        if (host.inputController.style != ControlStyle.TOUCH) {
            val st = host.inputController.style
            drawText(c, "${st.go}: SELECT  ${st.map}: REPLAY  ${st.back}: TITLE", rx + 114f, ry + 6f, withAlpha(cCream, 0.7f), 9.5f, 0.5f)
        }
    }

    private fun drawKillCam(c: Canvas, w: Float, h: Float) {
        val barH = 38f
        paint.style = Paint.Style.FILL; paint.color = Color.BLACK
        c.drawRect(0f, 0f, w, barH, paint)
        c.drawRect(0f, h - barH, w, h, paint)
        val safeL = host.safeInsetLeft / uiScale
        val safeR = host.safeInsetRight / uiScale
        drawText(c, "SHOT DOWN", 18f + safeL, barH * 0.5f, cCream, 17f, black = true)
        val sty = host.inputController.style
        val skipLabel = if (sty == ControlStyle.TOUCH) "TAP TO SKIP" else "${sty.go}: SKIP"
        drawText(c, skipLabel, w - 18f - safeR, h - barH * 0.5f, withAlpha(cCream, 0.8f), 11f, 1f)
        hits.add(HitItem(RectF(0f, 0f, width.toFloat(), height.toFloat()), { host.endKillCam() }))
    }

    private fun drawInitials(c: Canvas, w: Float, h: Float) {
        val cw = 300f; val ch = 310f
        val x = (w - cw) * 0.5f; val y = (h - ch) * 0.5f
        paint.style = Paint.Style.FILL; paint.color = withAlpha(cInk, 0.94f)
        c.drawRect(x, y, x + cw, y + ch, paint)

        drawText(c, "NEW HIGH SCORE", w * 0.5f, y + 28f, cGold, 22f, 0.5f, black = true)
        drawText(c, "${snapshot?.score ?: 0}", w * 0.5f, y + 56f, cCream, 20f, 0.5f)

        val txt = host.initials.text
        val slotW = 64f; val gap = 14f
        val sx0 = w * 0.5f - (3f * slotW + 2f * gap) * 0.5f
        val sy = y + 76f
        for (i in 0..2) {
            val sx = sx0 + i * (slotW + gap)
            val on = (host.initials.slot == i)
            drawButton(c, "^", sx, sy, slotW, 30f, fontSize = 16f) { host.initials.turn(i, 1) }
            drawButton(c, txt[i].toString(), sx, sy + 34f, slotW, 64f, selected = on, fontSize = 44f) { host.initials.slot = i }
            drawButton(c, "v", sx, sy + 102f, slotW, 30f, fontSize = 14f) { host.initials.turn(i, -1) }
        }

        drawButton(c, "DONE", w * 0.5f - 110f, y + 226f, 220f, 44f, primary = true, item = MenuItem.DONE) { host.saveRun() }
        val sty = host.inputController.style
        if (sty == ControlStyle.KEYBOARD) {
            drawText(c, "TYPE YOUR INITIALS   RETURN: DONE", w * 0.5f, y + 286f, withAlpha(cCream, 0.7f), 10f, 0.5f)
        } else if (sty != ControlStyle.TOUCH) {
            drawText(c, "UP / DOWN: LETTER   ${sty.go}: NEXT", w * 0.5f, y + 286f, withAlpha(cCream, 0.7f), 10f, 0.5f)
        }
    }

    private fun drawScores(c: Canvas, w: Float, h: Float) {
        val s = snapshot
        val after = (s?.survival == true)
        val cw = 620f; val ch = 304f
        val x = (w - cw) * 0.5f; val y = (h - ch) * 0.5f
        paint.style = Paint.Style.FILL; paint.color = withAlpha(cInk, 0.94f)
        c.drawRect(x, y, x + cw, y + ch, paint)

        val lx = x + 18f; var ly = y + 26f
        drawText(c, "SURVIVAL SCORES", lx, ly, cCream, 20f, black = true)
        ly += 24f

        fun drawRow(n: String, name: String, score: String, tm: String, dodged: String, jet: String, lvl: String, col: Int) {
            drawText(c, n, lx, ly, col, 11f, 0f)
            drawText(c, name, lx + 24f, ly, col, 11f, 0f)
            drawText(c, score, lx + 136f, ly, col, 11f, 1f)
            drawText(c, tm, lx + 192f, ly, col, 11f, 1f)
            drawText(c, dodged, lx + 254f, ly, col, 11f, 1f)
            drawText(c, jet, lx + 326f, ly, col, 11f, 1f)
            drawText(c, lvl, lx + 392f, ly, col, 11f, 1f)
            ly += 22f
        }
        drawRow("", "NAME", "SCORE", "TIME", "DODGED", "JET", "LEVEL", withAlpha(cCream, 0.6f))
        for (i in 0 until ScoreBoard.SIZE) {
            val e = host.board.entries.getOrNull(i)
            val mine = after && host.scorePlace == i
            val col = if (mine) cGold else (if (e != null) cCream else withAlpha(cCream, 0.35f))
            drawRow(
                "${i + 1}",
                e?.name ?: "---",
                e?.score?.toString() ?: "-",
                e?.let { formatClock(it.seconds.toFloat()) } ?: "-",
                e?.dodged?.toString() ?: "-",
                e?.let { Airframe.fromRaw(it.jet).label } ?: "-",
                e?.let { Difficulty.fromRaw(it.level).label } ?: "-",
                col
            )
        }

        val rx = x + cw - 188f; var ry = y + 24f
        if (after && s != null) {
            val outTitle = when (s.outcome) {
                1 -> "SHOT DOWN"
                2 -> "CRASHED"
                else -> "LEFT THE AREA"
            }
            drawText(c, outTitle, rx, ry, cCream, 18f, black = true)
            drawText(c, "SCORE ${s.score}", rx, ry + 24f, cAccent, 14f)
            drawText(c, "TIME ${formatClock(s.survived)}   WAVE ${s.wave}", rx, ry + 44f, withAlpha(cCream, 0.8f), 11f)
            drawText(c, "MISSILES DODGED ${s.evaded}", rx, ry + 62f, withAlpha(cCream, 0.8f), 11f)
            ry += 84f
            drawButton(c, "TRY AGAIN", rx, ry, 170f, 44f, primary = true, item = MenuItem.AGAIN) { host.startMission() }; ry += 52f
            drawButton(c, "REPLAY", rx, ry, 170f, 44f, item = MenuItem.REPLAY) { host.openReplay() }; ry += 52f
            drawButton(c, "MAIN MENU", rx, ry, 170f, 44f, item = MenuItem.QUIT) { host.toMenu() }
        } else {
            val jetLocked = host.locked(host.airframe)
            drawButton(c, "START", rx, ry, 170f, 44f, primary = true,
                item = MenuItem.SURVIVAL, opacity = if (jetLocked) 0.45f else 1f) { host.startSurvival() }; ry += 52f
            drawButton(c, "BACK", rx, ry, 170f, 44f, item = MenuItem.QUIT) { host.screen = Screen.MENU }
        }
    }

    private fun drawSettings(c: Canvas, w: Float, h: Float) {
        paint.style = Paint.Style.FILL; paint.color = Color.argb(128, 0, 0, 0)
        c.drawRect(0f, 0f, w, h, paint)

        val cw = 622f; val ch = 296f
        val x = (w - cw) * 0.5f; val y = (h - ch) * 0.5f
        paint.color = cInk; c.drawRect(x, y, x + cw, y + ch, paint)

        drawText(c, "SETTINGS", x + 18f, y + 24f, cCream, 20f, black = true)
        val lx = x + 18f; val rx = lx + 306f; val ty = y + 50f

        drawToggle(c, "Gyro steering",
            if (host.gyroAvailable) "Tilt to fly. The stick overrides it." else "Not available on this device.",
            lx, ty, 280f, host.gyro, !host.gyroAvailable, MenuItem.GYRO) { host.toggleGyro() }
        drawToggle(c, "First-person view", "HUD and pitch ladder only.", lx, ty + 46f, 280f, host.firstPerson, false, MenuItem.FIRST_PERSON) { host.toggleFirstPerson() }
        drawToggle(c, "Invert pitch", "Push up on the stick to climb.", lx, ty + 92f, 280f, host.invert, false, MenuItem.INVERT) { host.toggleInvert() }
        drawToggle(c, "Bomb button on the left", "Moves it above the stick.", lx, ty + 138f, 280f, host.bombLeft, false, MenuItem.BOMB_LEFT) { host.toggleBombLeft() }

        drawToggle(c, "Sharper graphics", "Full resolution, no PS1 look.", rx, ty, 280f, host.sharp, false, MenuItem.SHARP) { host.toggleSharp() }
        drawToggle(c, "PS1 dithering", "15-bit colour, 4x4 dot pattern.", rx, ty + 46f, 280f, host.dither, host.sharp, MenuItem.DITHER) { host.toggleDither() }
        drawToggle(c, "Vertex wobble", "PS1-style jittery edges.", rx, ty + 92f, 280f, host.wobble, host.sharp, MenuItem.WOBBLE) { host.toggleWobble() }
        drawToggle(c, "Sound", "Engine, missiles and explosions.", rx, ty + 138f, 280f, host.sound, false, MenuItem.SOUND) { host.toggleSound() }

        drawButton(c, "DONE", x + 18f, y + ch - 56f, 586f, 44f, primary = true, item = MenuItem.DONE) { host.settingsOpen = false }
    }

    private fun drawTrophies(c: Canvas, w: Float, h: Float) {
        paint.style = Paint.Style.FILL; paint.color = Color.argb(128, 0, 0, 0)
        c.drawRect(0f, 0f, w, h, paint)

        val cw = 636f; val ch = 310f
        val x = (w - cw) * 0.5f; val y = (h - ch) * 0.5f
        paint.color = cInk; c.drawRect(x, y, x + cw, y + ch, paint)

        drawText(c, "TROPHIES", x + 18f, y + 32f, cCream, 20f, black = true)
        drawButton(c, "DONE", x + cw - 108f, y + 12f, 90f, 40f, primary = true, item = MenuItem.DONE) { host.trophiesOpen = false }

        val my = y + 82f
        for (n in 1..host.finalSortie) {
            val cx = x + 36f + (n - 1) * 46f
            drawMedalIcon(c, cx, my, 32f, host.medalFor(n))
            drawText(c, "$n", cx, my + 26f, withAlpha(cCream, 0.8f), 11f, 0.5f)
        }

        val gy = y + 136f
        Trophy.entries.forEachIndexed { i, t ->
            val got = host.trophies.contains(t.raw)
            val gx = x + 22f + (i % 2) * 300f
            val gyi = gy + (i / 2) * 40f
            drawTrophyIcon(c, gx + 12f, gyi + 12f, t, if (got) cGold else withAlpha(cCream, 0.3f))
            drawText(c, t.title, gx + 34f, gyi + 6f, if (got) cGold else withAlpha(cCream, 0.75f), 13f)
            drawText(c, t.detail, gx + 34f, gyi + 22f, withAlpha(cCream, 0.75f), 10.5f)
        }
    }

    private fun drawReplay(c: Canvas, w: Float, h: Float) {
        val s = snapshot ?: return
        val safeL = host.safeInsetLeft / uiScale
        val safeR = host.safeInsetRight / uiScale

        drawText(c, "MISSION REPLAY", 16f + safeL, 24f, cCream, 20f, black = true)
        drawText(c, host.currentStage.name, 16f + safeL, 44f, cAccent, 12f)

        drawButton(c, if (s.replayFollow) "WHOLE MAP" else "FOLLOW JET", w - 230f - safeR, 12f, 120f, 40f,
            fontSize = 13f, item = MenuItem.FOLLOW) { NativeEngine.replayToggleFollow() }
        drawButton(c, if (s.survival) "SCORES" else "RESULTS", w - 104f - safeR, 12f, 92f, 40f,
            fontSize = 13f, item = MenuItem.DONE) { host.closeReplay() }

        // Top-left compact summary card
        val extraLines = (if (host.newJet) 1 else 0) + host.newTrophies.size
        val sumH = 44f + extraLines * 16f
        val sumW = 246f
        val sx0 = 12f + safeL; val sy0 = 60f
        paint.style = Paint.Style.FILL; paint.color = withAlpha(cInk, 0.75f)
        c.drawRect(sx0, sy0, sx0 + sumW, sy0 + sumH, paint)
        var tx = sx0 + 10f
        if (!s.survival) {
            drawMedalIcon(c, sx0 + 24f, sy0 + 22f, 30f, s.medal)
            tx = sx0 + 48f
        }
        val head = when {
            s.survival -> "SURVIVED ${formatClock(s.survived)}"
            s.outcome == 0 -> if (host.campaignDone) "CAMPAIGN WON" else "MISSION COMPLETE"
            else -> "MISSION FAILED"
        }
        drawText(c, head, tx, sy0 + 14f, cCream, 12f)
        val sub = if (s.outcome == 0) "${s.medal.label}  ${s.rating}/100  SCORE ${s.score}" else "SCORE ${s.score}"
        drawText(c, sub, tx, sy0 + 30f, cAccent, 11f)
        var ey = sy0 + 46f
        if (host.newJet) {
            drawText(c, "NEW JET: GHOST", tx, ey, cGold, 11f)
            ey += 16f
        }
        for (t in host.newTrophies) {
            drawText(c, t.title, tx, ey, cGold, 11f)
            ey += 16f
        }

        // Top-right action buttons
        val bx = w - 162f - safeR; var by = 60f
        if (host.canContinue) {
            drawButton(c, "NEXT MISSION", bx, by, 150f, 40f, primary = true, fontSize = 13f, item = MenuItem.NEXT) { host.nextSortie() }
            by += 48f
        }
        drawButton(c, if (s.outcome == 0) "FLY AGAIN" else "TRY AGAIN", bx, by, 150f, 40f,
            primary = !host.canContinue, fontSize = 13f, item = MenuItem.AGAIN) { host.startMission() }
        by += 48f
        drawButton(c, "MAIN MENU", bx, by, 150f, 40f, fontSize = 13f, item = MenuItem.QUIT) { host.toMenu() }

        // Bottom playback bar
        val barY = h - 62f
        paint.style = Paint.Style.FILL; paint.color = withAlpha(cInk, 0.75f)
        c.drawRect(0f, barY, w, h, paint)

        drawButton(c, if (s.replayPlaying) "PAUSE" else "PLAY", 12f + safeL, barY + 9f, 80f, 44f,
            primary = true, fontSize = 13f, item = MenuItem.PLAY) { NativeEngine.replayToggle() }
        drawButton(c, "x${s.replaySpeed.toInt()}", 104f + safeL, barY + 9f, 56f, 44f,
            fontSize = 13f, item = MenuItem.SPEED) { NativeEngine.replayCycleSpeed() }

        val sx = 176f + safeL
        val sw = max(80f, w - 310f - safeL - safeR)
        val sy = barY + 31f
        paint.style = Paint.Style.FILL
        paint.color = withAlpha(cCream, 0.25f)
        c.drawRect(sx, sy - 2f, sx + sw, sy + 2f, paint)
        val prog = (s.replayTime / max(1f, s.replayLength)).coerceIn(0f, 1f)
        paint.color = cAccent
        c.drawRect(sx, sy - 2f, sx + sw * prog, sy + 2f, paint)
        paint.color = cCream
        c.drawCircle(sx + sw * prog, sy, 8f, paint)
        drawFocusRing(c, sx, barY + 14f, sw, 34f, host.cursor == MenuItem.SCRUB)

        replaySliderScreen.set(sx * uiScale, (barY + 6f) * uiScale, (sx + sw) * uiScale, (barY + 56f) * uiScale)
        hits.add(HitItem(RectF(replaySliderScreen), null, isSlider = true))

        drawText(c, "${formatClock(s.replayTime)} / ${formatClock(s.replayLength)}", w - 16f - safeR, sy, cCream, 12f, 1f)
    }
}
