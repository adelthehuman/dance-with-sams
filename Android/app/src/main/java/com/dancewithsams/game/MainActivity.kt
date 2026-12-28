package com.dancewithsams.game

import android.app.Activity
import android.content.Context
import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import android.opengl.GLSurfaceView
import android.os.*
import android.view.*
import android.widget.FrameLayout
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10
import kotlin.math.*
import kotlin.random.Random

class MainActivity : Activity(), GLSurfaceView.Renderer, SensorEventListener {

    private lateinit var glView: GLSurfaceView
    private lateinit var hudView: HudView
    private lateinit var uiOverlay: UiOverlay
    private lateinit var prefs: android.content.SharedPreferences
    private var sensorManager: SensorManager? = null
    private var gravitySensor: Sensor? = null
    private var vibrator: Vibrator? = null

    val inputController = InputController()
    val finalSortie: Int by lazy { NativeEngine.getFinalSortie() }
    val stages: List<StageInfo> by lazy { (1..finalSortie).map { StageInfo.load(it) } }
    private var finishingMission = false
    private var endingKillCam = false

    @Volatile var screen = Screen.MENU
    @Volatile var loading = true
    @Volatile var settingsOpen = false
    @Volatile var trophiesOpen = false
    @Volatile var sortie = 1
    @Volatile var unlocked = 1
    @Volatile var difficulty = Difficulty.MEDIUM
    @Volatile var airframe = Airframe.STRIKER
    @Volatile var best = 0
    @Volatile var titleTime = 0f
    @Volatile var survivalMode = false
    @Volatile var newJet = false
    @Volatile var scorePlace: Int? = null
    @Volatile var focus = MenuItem.FLY

    val board = ScoreBoard()
    val initials = Initials("AAA")
    private val menuPad = MenuPad()
    private val padPower = PadPower()
    private var lastPanelKey = -1

    // iPhone-matching settings
    @Volatile var gyro = false
    @Volatile var invert = false
    @Volatile var firstPerson = false
    @Volatile var bombLeft = false
    @Volatile var wobble = true
    @Volatile var sharp = false
    @Volatile var dither = true
    @Volatile var sound = true

    val gyroAvailable: Boolean get() = gravitySensor != null

    // Live flight controls
    @Volatile var stickX = 0f
    @Volatile var stickY = 0f
    @Volatile var stickHeld = false
    @Volatile var throttle = 0.7f
    @Volatile var rudder = 0f

    // Safe area display cutout insets (pixels)
    @Volatile var safeInsetLeft = 0f
    @Volatile var safeInsetRight = 0f
    @Volatile var safeInsetBottom = 0f

    // Gyro gravity vector
    @Volatile private var gravX = 0f
    @Volatile private var gravY = 0f
    @Volatile private var gravZ = -9.81f
    @Volatile private var hasGravity = false
    @Volatile private var neutralLean: Float? = null
    @Volatile private var lastRotation = Surface.ROTATION_90

    val medals = IntArray(13)
    val trophies = HashSet<String>()
    var newTrophies: List<Trophy> = emptyList()
    var currentStage: StageInfo = StageInfo(1, "FIRST LIGHT", "ISLAND", "DAY", 3, 1, 0)
    var campaignDone = false

    val ghostEarned: Boolean get() = medalFor(finalSortie) != Medal.NONE
    fun locked(a: Airframe): Boolean = a == Airframe.GHOST && !ghostEarned
    val canContinue: Boolean
        get() = snapshot?.outcome == 0 && !campaignDone && sortie < unlocked && snapshot?.survival != true
    val cursor: MenuItem
        get() = if (inputController.style == ControlStyle.TOUCH) MenuItem.NONE else focus

    private var lastNs = 0L

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)

        prefs = getSharedPreferences("dance_with_sams", Context.MODE_PRIVATE)
        loadPrefs()

        sensorManager = getSystemService(Context.SENSOR_SERVICE) as? SensorManager
        gravitySensor = sensorManager?.getDefaultSensor(Sensor.TYPE_GRAVITY)
            ?: sensorManager?.getDefaultSensor(Sensor.TYPE_ACCELEROMETER)

        val vm = getSystemService(Context.VIBRATOR_MANAGER_SERVICE) as? VibratorManager
        vibrator = vm?.defaultVibrator

        currentStage = StageInfo.load(sortie)
        NativeEngine.audioSetMuted(!sound)
        NativeEngine.loadGame(sortie, 0, difficulty.raw, airframe.raw, true)

        val root = FrameLayout(this)
        glView = GLSurfaceView(this).apply {
            setEGLContextClientVersion(3)
            setEGLConfigChooser(8, 8, 8, 8, 16, 0)
            preserveEGLContextOnPause = true
            setRenderer(this@MainActivity)
            renderMode = GLSurfaceView.RENDERMODE_CONTINUOUSLY
        }
        hudView = HudView(this, this)
        uiOverlay = UiOverlay(this, this)

        root.addView(glView, FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT)
        root.addView(hudView, FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT)
        root.addView(uiOverlay, FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT)
        setContentView(root)

        root.setOnApplyWindowInsetsListener { _, insets ->
            val cut = insets.displayCutout
            safeInsetLeft = (cut?.safeInsetLeft ?: 0).toFloat()
            safeInsetRight = (cut?.safeInsetRight ?: 0).toFloat()
            safeInsetBottom = (cut?.safeInsetBottom ?: 0).toFloat()
            insets
        }
        applyImmersiveMode()
    }

    private fun applyImmersiveMode() {
        window.setDecorFitsSystemWindows(false)
        window.insetsController?.let { c ->
            c.hide(WindowInsets.Type.statusBars() or WindowInsets.Type.navigationBars())
            c.systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) applyImmersiveMode()
    }

    override fun onResume() {
        super.onResume()
        glView.onResume()
        NativeEngine.audioStart()
        if (gyro) startGyro()
        applyImmersiveMode()
    }

    override fun onPause() {
        super.onPause()
        if (screen == Screen.PLAYING) pauseGame()
        NativeEngine.audioSilence()
        NativeEngine.audioStop()
        stopGyro()
        glView.onPause()
    }

    @Deprecated("Deprecated in Java")
    override fun onBackPressed() {
        when {
            settingsOpen || trophiesOpen -> { settingsOpen = false; trophiesOpen = false }
            screen == Screen.PLAYING -> pauseGame()
            screen == Screen.PAUSED -> resumeGame()
            screen == Screen.KILLCAM -> endKillCam()
            screen == Screen.INITIALS -> saveRun()
            screen == Screen.SCORES -> if (snapshot?.survival == true) toMenu() else screen = Screen.MENU
            screen == Screen.REPLAY -> closeReplay()
            screen == Screen.DEBRIEF -> toMenu()
            else -> super.onBackPressed()
        }
    }

    override fun onKeyDown(keyCode: Int, event: KeyEvent): Boolean {
        if (inputController.onKeyDown(keyCode, event)) return true
        return super.onKeyDown(keyCode, event)
    }

    override fun onKeyUp(keyCode: Int, event: KeyEvent): Boolean {
        if (inputController.onKeyUp(keyCode, event)) return true
        return super.onKeyUp(keyCode, event)
    }

    override fun onGenericMotionEvent(event: MotionEvent): Boolean {
        if (inputController.onGenericMotion(event)) return true
        return super.onGenericMotionEvent(event)
    }

    // MARK: Persistence

    private fun loadPrefs() {
        gyro = prefs.getBoolean("gyro", false)
        invert = prefs.getBoolean("invert", false)
        firstPerson = prefs.getBoolean("firstPerson", false)
        bombLeft = prefs.getBoolean("bombLeft", false)
        wobble = prefs.getBoolean("wobble", true)
        sharp = prefs.getBoolean("sharp", false)
        dither = prefs.getBoolean("dither", true)
        sound = prefs.getBoolean("sound", true)
        unlocked = prefs.getInt("unlocked", 1).coerceIn(1, finalSortie)
        sortie = unlocked
        difficulty = Difficulty.fromRaw(prefs.getInt("difficulty", Difficulty.MEDIUM.raw))
        best = prefs.getInt("best", 0)
        val mStr = prefs.getString("medals", "") ?: ""
        if (mStr.isNotEmpty()) {
            mStr.split(",").forEachIndexed { idx, s -> if (idx < medals.size) medals[idx] = s.toIntOrNull() ?: 0 }
        }
        val tSet = prefs.getStringSet("trophies", emptySet()) ?: emptySet()
        trophies.clear(); trophies.addAll(tSet)
        val savedAf = Airframe.fromRaw(prefs.getInt("airframe", Airframe.STRIKER.raw))
        airframe = if (locked(savedAf)) Airframe.STRIKER else savedAf
        initials.setText(prefs.getString("initials", "AAA") ?: "AAA")
        board.load(prefs.getString("survivalBoard", "") ?: "")
    }

    private fun savePrefs() {
        prefs.edit()
            .putBoolean("gyro", gyro)
            .putBoolean("invert", invert)
            .putBoolean("firstPerson", firstPerson)
            .putBoolean("bombLeft", bombLeft)
            .putBoolean("wobble", wobble)
            .putBoolean("sharp", sharp)
            .putBoolean("dither", dither)
            .putBoolean("sound", sound)
            .putInt("unlocked", unlocked)
            .putInt("difficulty", difficulty.raw)
            .putInt("airframe", airframe.raw)
            .putInt("best", best)
            .putString("medals", medals.joinToString(","))
            .putStringSet("trophies", HashSet(trophies))
            .putString("initials", initials.text)
            .putString("survivalBoard", board.serialize())
            .apply()
    }

    fun medalFor(n: Int): Medal {
        val id = stages[(n - 1).coerceIn(0, stages.lastIndex)].id
        return if (id in 1..medals.size) Medal.fromRaw(medals[id - 1]) else Medal.NONE
    }

    // MARK: Settings actions

    fun toggleGyro() { gyro = !gyro; if (gyro) startGyro() else stopGyro(); savePrefs() }
    fun toggleFirstPerson() { firstPerson = !firstPerson; savePrefs() }
    fun toggleInvert() { invert = !invert; savePrefs() }
    fun toggleBombLeft() { bombLeft = !bombLeft; savePrefs() }
    fun toggleSharp() { sharp = !sharp; savePrefs() }
    fun toggleDither() { dither = !dither; savePrefs() }
    fun toggleWobble() { wobble = !wobble; savePrefs() }
    fun toggleSound() { sound = !sound; NativeEngine.audioSetMuted(!sound); savePrefs() }

    // MARK: Navigation

    fun selectSortie(n: Int) {
        if (n < 1 || n > unlocked || n == sortie) return
        sortie = n
        currentStage = stages[sortie - 1]
        loadMission(attract = true)
    }

    fun selectDifficulty(d: Difficulty) {
        if (difficulty == d) return
        difficulty = d
        savePrefs()
        if (screen == Screen.MENU) loadMission(attract = true)
    }

    fun selectAirframe(a: Airframe) {
        if (airframe == a) return
        airframe = a
        if (!locked(a)) savePrefs()
        if (screen == Screen.MENU) loadMission(attract = true)
    }

    private fun loadMission(attract: Boolean) {
        val layout = Random.nextInt(1, 1_000_000)
        if (!attract && survivalMode) {
            NativeEngine.loadSurvival(layout, difficulty.raw, airframe.raw)
        } else {
            NativeEngine.loadGame(sortie, layout, difficulty.raw, airframe.raw, attract)
        }
    }

    fun fly() {
        if (locked(airframe)) return
        survivalMode = false
        startMission()
    }

    fun startSurvival() {
        if (locked(airframe)) return
        survivalMode = true
        startMission()
    }

    fun startMission() {
        if (locked(airframe)) return
        stickX = 0f; stickY = 0f; stickHeld = false; throttle = 0.7f; rudder = 0f
        neutralLean = null
        finishingMission = false
        endingKillCam = false
        newJet = false
        newTrophies = emptyList()
        scorePlace = null
        hudView.releaseAllTouches()
        inputController.reset()
        currentStage = if (survivalMode) StageInfo.SURVIVAL else stages[sortie - 1]
        loadMission(attract = false)
        NativeEngine.audioSilence()
        NativeEngine.audioBoom(0.35f)
        titleTime = 0f
        screen = Screen.TITLE
    }

    fun skipTitle() { if (screen == Screen.TITLE) screen = Screen.PLAYING }
    fun pauseGame() { if (screen == Screen.PLAYING) { screen = Screen.PAUSED; NativeEngine.audioSilence() } }
    fun resumeGame() { neutralLean = null; screen = Screen.PLAYING }

    fun toMenu() {
        survivalMode = false
        currentStage = stages[sortie - 1]
        loadMission(attract = true)
        screen = Screen.MENU
        NativeEngine.audioSilence()
    }

    fun openReplay() {
        NativeEngine.openReplay()
        screen = Screen.REPLAY
    }

    fun closeReplay() {
        NativeEngine.closeReplay()
        screen = if (snapshot?.survival == true) Screen.SCORES else Screen.DEBRIEF
    }

    fun nextSortie() {
        survivalMode = false
        sortie = min(sortie + 1, unlocked)
        startMission()
    }

    fun saveRun() {
        val snap = snapshot
        if (snap != null && snap.survival) {
            scorePlace = board.record(
                initials.text, snap.score, snap.survived.toInt(),
                snap.evaded, snap.airframe.raw, snap.difficulty.raw
            )
            savePrefs()
        }
        screen = Screen.SCORES
    }

    private fun flightOver(snap: Snapshot) {
        NativeEngine.audioSilence()
        NativeEngine.clearHitFlash()
        if (snap.outcome == 1 && NativeEngine.startKillCam()) {
            endingKillCam = false
            screen = Screen.KILLCAM
            return
        }
        finishMission(snap)
    }

    fun endKillCam() {
        if (screen != Screen.KILLCAM) return
        NativeEngine.endKillCam()
        snapshot?.let { finishMission(it) } ?: run { screen = Screen.DEBRIEF }
    }

    private fun finishMission(snap: Snapshot) {
        NativeEngine.audioSilence()
        NativeEngine.clearHitFlash()
        if (snap.survival) {
            if (board.makes(snap.score)) {
                initials.slot = 0
                screen = Screen.INITIALS
            } else {
                scorePlace = null
                screen = Screen.SCORES
            }
            return
        }
        val hadGhost = ghostEarned
        best = max(best, snap.score)
        val idx = snap.stageId - 1
        if (idx in medals.indices) medals[idx] = max(medals[idx], snap.medal.raw)
        val won = ArrayList(snap.earnedTrophies)
        if (medals.all { it == Medal.GOLD.raw }) won.add(Trophy.ACE)
        newTrophies = won.filter { !trophies.contains(it.raw) }
        newTrophies.forEach { trophies.add(it.raw) }
        newJet = !hadGhost && ghostEarned
        campaignDone = (snap.outcome == 0 && sortie == finalSortie)
        if (snap.outcome == 0) unlocked = min(max(unlocked, sortie + 1), finalSortie)
        savePrefs()
        if (snap.outcome == 0) openReplay()
        else screen = Screen.DEBRIEF
    }

    // MARK: Controller / Keyboard Menu Navigation

    private fun currentPanelKey(): Int = when {
        settingsOpen -> 100
        trophiesOpen -> 101
        else -> screen.ordinal
    }

    private fun menuGrid(): List<List<MenuItem>> {
        if (settingsOpen) {
            return listOf(
                listOf(MenuItem.GYRO, MenuItem.SHARP),
                listOf(MenuItem.FIRST_PERSON, MenuItem.DITHER),
                listOf(MenuItem.INVERT, MenuItem.WOBBLE),
                listOf(MenuItem.BOMB_LEFT, MenuItem.SOUND),
                listOf(MenuItem.DONE)
            )
        }
        if (trophiesOpen) return listOf(listOf(MenuItem.DONE))
        return when (screen) {
            Screen.MENU -> listOf(
                listOf(MenuItem.MISSION, MenuItem.SURVIVAL, MenuItem.SCORES),
                listOf(MenuItem.LEVEL, MenuItem.SURVIVAL, MenuItem.SCORES),
                listOf(MenuItem.FLY, MenuItem.JET),
                listOf(MenuItem.SETTINGS, MenuItem.TROPHIES, MenuItem.JET)
            )
            Screen.PAUSED -> listOf(
                listOf(MenuItem.RESUME), listOf(MenuItem.RESTART),
                listOf(MenuItem.SETTINGS), listOf(MenuItem.QUIT)
            )
            Screen.DEBRIEF -> {
                val rows = ArrayList<List<MenuItem>>()
                if (canContinue) rows.add(listOf(MenuItem.NEXT))
                rows.add(listOf(MenuItem.AGAIN))
                rows.add(listOf(MenuItem.REPLAY))
                rows.add(listOf(MenuItem.QUIT))
                rows
            }
            Screen.SCORES -> {
                if (snapshot?.survival == true) {
                    listOf(listOf(MenuItem.AGAIN), listOf(MenuItem.REPLAY), listOf(MenuItem.QUIT))
                } else {
                    listOf(listOf(MenuItem.SURVIVAL), listOf(MenuItem.QUIT))
                }
            }
            Screen.REPLAY -> {
                val rows = ArrayList<List<MenuItem>>()
                rows.add(listOf(MenuItem.FOLLOW, MenuItem.DONE))
                if (canContinue) rows.add(listOf(MenuItem.NEXT))
                rows.add(listOf(MenuItem.AGAIN))
                rows.add(listOf(MenuItem.QUIT))
                rows.add(listOf(MenuItem.PLAY, MenuItem.SPEED, MenuItem.SCRUB))
                rows
            }
            Screen.INITIALS -> listOf(listOf(MenuItem.DONE))
            else -> emptyList()
        }
    }

    private fun enteredPanel(key: Int) {
        menuPad.reset()
        focus = when (key) {
            100 -> MenuItem.DONE
            101 -> MenuItem.DONE
            Screen.MENU.ordinal -> MenuItem.FLY
            Screen.PAUSED.ordinal -> MenuItem.RESUME
            Screen.DEBRIEF.ordinal -> if (canContinue) MenuItem.NEXT else MenuItem.AGAIN
            Screen.SCORES.ordinal -> if (snapshot?.survival == true) MenuItem.AGAIN else MenuItem.SURVIVAL
            Screen.REPLAY.ordinal -> if (canContinue) MenuItem.NEXT else MenuItem.AGAIN
            Screen.INITIALS.ordinal -> MenuItem.DONE
            else -> MenuItem.NONE
        }
    }

    private fun moveFocus(dx: Int, dy: Int) {
        if (dx == 0 && dy == 0) return
        if (dx != 0) {
            when (focus) {
                MenuItem.MISSION -> { selectSortie(sortie + dx); return }
                MenuItem.LEVEL -> {
                    val next = (difficulty.raw + dx).coerceIn(0, 3)
                    selectDifficulty(Difficulty.fromRaw(next))
                    return
                }
                MenuItem.JET -> {
                    if (dx < 0 && airframe == Airframe.STRIKER) {
                        focus = MenuItem.FLY; return
                    }
                    selectAirframe(if (dx > 0) Airframe.GHOST else Airframe.STRIKER)
                    return
                }
                MenuItem.SCRUB -> {
                    snapshot?.let {
                        NativeEngine.replayScrub(it.replayTime + dx * max(2f, it.replayLength * 0.04f))
                    }
                    return
                }
                else -> {}
            }
        }
        val grid = menuGrid()
        if (grid.isEmpty()) return
        var r = -1; var c = -1
        outer@ for (ri in grid.indices) {
            for (ci in grid[ri].indices) {
                if (grid[ri][ci] == focus) { r = ri; c = ci; break@outer }
            }
        }
        if (r < 0) { focus = grid[0][0]; return }
        if (dy != 0) {
            var nr = r
            for (step in 1..grid.size) {
                nr = (r + dy * step).mod(grid.size)
                val nc = min(c, grid[nr].lastIndex)
                if (grid[nr][nc] != focus) { focus = grid[nr][nc]; return }
            }
        } else if (dx != 0) {
            val row = grid[r]
            var nc = c
            for (step in 1..row.size) {
                nc = (c + dx * step).mod(row.size)
                if (row[nc] != focus) { focus = row[nc]; return }
            }
        }
    }

    private fun activateFocus() {
        when (focus) {
            MenuItem.FLY -> fly()
            MenuItem.SURVIVAL -> startSurvival()
            MenuItem.SCORES -> screen = Screen.SCORES
            MenuItem.SETTINGS -> settingsOpen = true
            MenuItem.TROPHIES -> trophiesOpen = true
            MenuItem.RESUME -> resumeGame()
            MenuItem.RESTART -> startMission()
            MenuItem.QUIT -> if (screen == Screen.SCORES && snapshot?.survival != true) screen = Screen.MENU else toMenu()
            MenuItem.NEXT -> nextSortie()
            MenuItem.AGAIN -> startMission()
            MenuItem.REPLAY -> openReplay()
            MenuItem.GYRO -> if (gyroAvailable) toggleGyro()
            MenuItem.FIRST_PERSON -> toggleFirstPerson()
            MenuItem.SHARP -> toggleSharp()
            MenuItem.INVERT -> toggleInvert()
            MenuItem.BOMB_LEFT -> toggleBombLeft()
            MenuItem.DITHER -> if (!sharp) toggleDither()
            MenuItem.WOBBLE -> if (!sharp) toggleWobble()
            MenuItem.SOUND -> toggleSound()
            MenuItem.DONE -> when {
                settingsOpen -> settingsOpen = false
                trophiesOpen -> trophiesOpen = false
                screen == Screen.INITIALS -> saveRun()
                screen == Screen.REPLAY -> closeReplay()
                else -> {}
            }
            MenuItem.FOLLOW -> NativeEngine.replayToggleFollow()
            MenuItem.PLAY -> NativeEngine.replayToggle()
            MenuItem.SPEED -> NativeEngine.replayCycleSpeed()
            else -> {}
        }
    }

    // MARK: Gyroscope steering (matching GameModel.swift tilt())

    private fun startGyro() {
        val s = gravitySensor ?: return
        neutralLean = null
        sensorManager?.registerListener(this, s, SensorManager.SENSOR_DELAY_GAME)
    }

    private fun stopGyro() {
        sensorManager?.unregisterListener(this)
        hasGravity = false
    }

    override fun onSensorChanged(event: SensorEvent) {
        if (event.sensor.type == Sensor.TYPE_GRAVITY || event.sensor.type == Sensor.TYPE_ACCELEROMETER) {
            val alpha = if (event.sensor.type == Sensor.TYPE_GRAVITY) 1f else 0.25f
            gravX += (event.values[0] - gravX) * alpha
            gravY += (event.values[1] - gravY) * alpha
            gravZ += (event.values[2] - gravZ) * alpha
            hasGravity = true
        }
    }

    override fun onAccuracyChanged(sensor: Sensor?, accuracy: Int) {}

    private fun computeTilt(): FloatArray? {
        if (!gyro || !hasGravity) return null
        val rot = display?.rotation ?: Surface.ROTATION_90
        if (rot != lastRotation) { lastRotation = rot; neutralLean = null }
        val s = if (rot == Surface.ROTATION_270) -1f else 1f
        val right = gravY * s
        val up = gravX * s
        val gz = -gravZ
        val roll = atan2(right, sqrt(up * up + gz * gz))
        val lean = atan2(-gz, -up)
        if (neutralLean == null) neutralLean = lean
        var d = (neutralLean ?: lean) - lean
        d = atan2(sin(d), cos(d))
        fun shape(a: Float, full: Float): Float {
            val dead = 0.03f
            return if (abs(a) < dead) 0f else ((a - dead * sign(a)) / full).coerceIn(-1f, 1f)
        }
        return floatArrayOf(shape(roll, 0.6f), shape(d, 0.42f))
    }

    private fun triggerHaptics(flags: Int) {
        val v = vibrator ?: return
        if (!v.hasVibrator()) return
        val amp = when {
            (flags and 8) != 0 -> 255
            (flags and 4) != 0 -> 180
            (flags and 2) != 0 -> 128
            else -> return
        }
        v.vibrate(VibrationEffect.createOneShot(22L, amp))
    }

    // MARK: GLSurfaceView.Renderer

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
        NativeEngine.surfaceCreated()
        lastNs = System.nanoTime()
        loading = false
    }

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
        NativeEngine.surfaceChanged(width, height)
    }

    override fun onDrawFrame(gl: GL10?) {
        val now = System.nanoTime()
        val dt = if (lastNs == 0L) 1f / 60f else min(0.1f, (now - lastNs) / 1e9f)
        lastNs = now

        val panelKey = currentPanelKey()
        if (panelKey != lastPanelKey) {
            lastPanelKey = panelKey
            enteredPanel(panelKey)
        }
        inputController.typing = (screen == Screen.INITIALS && !settingsOpen && !trophiesOpen)

        val f = inputController.read(dt)
        val p = f.pressed
        if (settingsOpen || trophiesOpen) {
            val (dx, dy) = menuPad.step(f.menuX, f.menuY, dt)
            moveFocus(dx, dy)
            if (f.go) activateFocus()
            if (f.back || p.menu) { settingsOpen = false; trophiesOpen = false }
        } else {
            when (screen) {
                Screen.PLAYING -> {
                    if (f.style != ControlStyle.TOUCH) {
                        stickX = f.stickX; stickY = f.stickY
                        stickHeld = (f.stickX != 0f || f.stickY != 0f)
                        rudder = f.rudder
                        throttle = if (f.style.isPad) padPower.step(throttle, f.power, dt)
                        else (throttle + f.power * dt * 0.75f).coerceIn(0f, 1f)
                        if (p.menu) pauseGame()
                        if (p.top) toggleFirstPerson()
                        if (p.right && !survivalMode) { NativeEngine.dropBomb(); hudView.flashBomb() }
                        if (p.bottom && !survivalMode) { NativeEngine.releaseChaff(); hudView.flashChaff() }
                        if (p.left) hudView.cycleRange()
                    }
                }
                Screen.TITLE -> {
                    titleTime += dt
                    if (titleTime >= 3f || f.go || f.back || p.right || p.menu) skipTitle()
                }
                Screen.KILLCAM -> {
                    if (f.go || f.back || p.menu) endKillCam()
                }
                Screen.INITIALS -> {
                    for (ch in f.typed) initials.type(ch)
                    if (f.backspace) initials.backspace()
                    val (dx, dy) = menuPad.step(f.menuX, f.menuY, dt)
                    if (dx != 0) initials.slot = (initials.slot + dx).coerceIn(0, 2)
                    if (dy != 0) initials.turn(initials.slot, -dy)
                    if (f.go) {
                        if (f.style == ControlStyle.KEYBOARD || initials.slot >= 2) saveRun()
                        else initials.slot++
                    }
                    if (f.back) {
                        if (initials.slot > 0) initials.backspace()
                        else saveRun()
                    }
                }
                Screen.MENU -> if (!loading) {
                    val (dx, dy) = menuPad.step(f.menuX, f.menuY, dt)
                    moveFocus(dx, dy)
                    if (f.go) activateFocus()
                }
                Screen.PAUSED -> {
                    val (dx, dy) = menuPad.step(f.menuX, f.menuY, dt)
                    moveFocus(dx, dy)
                    if (f.go) activateFocus()
                    if (f.back || p.menu) resumeGame()
                }
                Screen.DEBRIEF -> {
                    val (dx, dy) = menuPad.step(f.menuX, f.menuY, dt)
                    moveFocus(dx, dy)
                    if (f.go) activateFocus()
                    else if (p.left) openReplay()
                    else if (f.back) toMenu()
                }
                Screen.SCORES -> {
                    val (dx, dy) = menuPad.step(f.menuX, f.menuY, dt)
                    moveFocus(dx, dy)
                    if (f.go) activateFocus()
                    else if (f.back) {
                        if (snapshot?.survival == true) toMenu() else screen = Screen.MENU
                    }
                }
                Screen.REPLAY -> {
                    val (dx, dy) = menuPad.step(f.menuX, f.menuY, dt)
                    moveFocus(dx, dy)
                    if (f.go) activateFocus()
                    else if (f.back) closeReplay()
                    else if (p.left) NativeEngine.replayToggleFollow()
                }
            }
        }

        if (screen == Screen.PLAYING) {
            fun curve(x: Float) = x * (0.45f + 0.55f * abs(x))
            fun quick(x: Float) = x * (0.65f + 0.35f * abs(x))
            var roll = curve(stickX)
            var pitch = quick(stickY) * if (invert) -1f else 1f
            if (!stickHeld) {
                computeTilt()?.let { roll = it[0]; pitch = it[1] }
            }
            NativeEngine.setInput(roll, pitch, throttle, rudder)
        }

        val attractRunning = (screen == Screen.MENU || (screen == Screen.SCORES && snapshot?.survival != true))
        val flags = NativeEngine.stepAndRender(
            dt,
            screen == Screen.PLAYING,
            attractRunning,
            firstPerson,
            dither,
            wobble,
            sharp,
            screen == Screen.REPLAY,
            screen == Screen.KILLCAM
        )

        val snap = Snapshot(NativeEngine.getSnapshot(), NativeEngine.getSnapshotStrings())
        snapshot = snap
        hudView.snapshot = snap
        uiOverlay.snapshot = snap

        if ((flags and 14) != 0) triggerHaptics(flags)
        if ((flags and 1) != 0 && screen == Screen.PLAYING && !finishingMission) {
            finishingMission = true
            runOnUiThread { flightOver(snap) }
        }
        if ((flags and 16) != 0 && screen == Screen.KILLCAM && !endingKillCam) {
            endingKillCam = true
            runOnUiThread { endKillCam() }
        }

        hudView.postInvalidateOnAnimation()
        uiOverlay.postInvalidateOnAnimation()
    }

    @Volatile var snapshot: Snapshot? = null
}
