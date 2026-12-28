package com.dancewithsams.game

import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sqrt

enum class ControlStyle(
    val bomb: String, val chaff: String, val map: String, val camera: String,
    val rudderL: String, val rudderR: String, val power: String,
    val steer: String, val move: String, val go: String, val back: String, val pause: String
) {
    TOUCH("", "", "", "", "", "", "", "", "", "", "", ""),
    KEYBOARD("SPACE", "SHIFT", "M", "C", "LEFT", "RIGHT", "UP / DOWN", "WASD", "ARROWS", "RETURN", "ESC", "ESC"),
    XBOX("B", "A", "X", "Y", "LB", "RB", "LT / RT", "LEFT STICK", "STICK / D-PAD", "A", "B", "MENU"),
    PLAYSTATION("\u25CB", "\u2715", "\u25A1", "\u25B3", "L1", "R1", "L2 / R2", "LEFT STICK", "STICK / D-PAD", "\u2715", "\u25CB", "OPTIONS"),
    NINTENDO("A", "B", "Y", "X", "L", "R", "ZL / ZR", "LEFT STICK", "STICK / D-PAD", "B", "A", "+");

    val isPad: Boolean get() = this == XBOX || this == PLAYSTATION || this == NINTENDO
}

class InputController {
    data class Buttons(
        var bottom: Boolean = false, var right: Boolean = false, var left: Boolean = false,
        var top: Boolean = false, var menu: Boolean = false,
        var padLeft: Boolean = false, var padRight: Boolean = false,
        var padUp: Boolean = false, var padDown: Boolean = false
    )

    data class Frame(
        var style: ControlStyle = ControlStyle.TOUCH,
        var stickX: Float = 0f, var stickY: Float = 0f,
        var rudder: Float = 0f, var power: Float = 0f,
        var menuX: Float = 0f, var menuY: Float = 0f,
        var pressed: Buttons = Buttons(),
        var go: Boolean = false, var back: Boolean = false,
        var typed: List<Char> = emptyList(),
        var backspace: Boolean = false
    )

    var style: ControlStyle = ControlStyle.TOUCH
        private set
    @Volatile var typing: Boolean = false

    private var kx = 0f
    private var ky = 0f
    private val heldKeys = HashSet<Int>()
    private val tappedKeys = HashSet<Int>()
    private val typedChars = ArrayList<Char>()
    private var backspaced = false

    private var padStickX = 0f
    private var padStickY = 0f
    private var padPower = 0f
    private var padDpadX = 0f
    private var padDpadY = 0f
    private val heldPadButtons = HashSet<Int>()
    private var lastPadStyle = ControlStyle.XBOX

    private var oldPad = Buttons()
    private var oldKey = Buttons()
    private var oldGo = false

    fun touched() {
        style = ControlStyle.TOUCH
    }

    fun reset() {
        kx = 0f; ky = 0f
        tappedKeys.clear()
        synchronized(typedChars) { typedChars.clear(); backspaced = false }
    }

    fun onKeyDown(keyCode: Int, event: KeyEvent): Boolean {
        val src = event.source
        val isPad = (src and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
            (src and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
        if (isPad) {
            detectPadStyle(event.device)
            heldPadButtons.add(keyCode)
            style = lastPadStyle
            return isHandledGamepadKey(keyCode)
        }
        if (typing) {
            if (keyCode in KeyEvent.KEYCODE_A..KeyEvent.KEYCODE_Z) {
                val ch = ('A'.code + (keyCode - KeyEvent.KEYCODE_A)).toChar()
                synchronized(typedChars) { typedChars.add(ch) }
                style = ControlStyle.KEYBOARD
                return true
            }
            if (keyCode == KeyEvent.KEYCODE_DEL) {
                synchronized(typedChars) { backspaced = true }
                style = ControlStyle.KEYBOARD
                return true
            }
        }
        if (isHandledKeyboardKey(keyCode)) {
            heldKeys.add(keyCode)
            tappedKeys.add(keyCode)
            style = ControlStyle.KEYBOARD
            return true
        }
        return false
    }

    fun onKeyUp(keyCode: Int, event: KeyEvent): Boolean {
        val src = event.source
        val isPad = (src and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
            (src and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
        if (isPad) {
            heldPadButtons.remove(keyCode)
            return isHandledGamepadKey(keyCode)
        }
        if (isHandledKeyboardKey(keyCode)) {
            heldKeys.remove(keyCode)
            return true
        }
        return false
    }

    fun onGenericMotion(event: MotionEvent): Boolean {
        if ((event.source and InputDevice.SOURCE_JOYSTICK) != InputDevice.SOURCE_JOYSTICK) return false
        detectPadStyle(event.device)
        val rawX = event.getAxisValue(MotionEvent.AXIS_X)
        val rawY = event.getAxisValue(MotionEvent.AXIS_Y)
        val dz = deadZone(rawX, rawY)
        padStickX = dz[0]
        padStickY = dz[1]
        val rt = max(event.getAxisValue(MotionEvent.AXIS_RTRIGGER), event.getAxisValue(MotionEvent.AXIS_GAS))
        val lt = max(event.getAxisValue(MotionEvent.AXIS_LTRIGGER), event.getAxisValue(MotionEvent.AXIS_BRAKE))
        var pwr = rt - lt
        if (abs(pwr) < 0.06f) pwr = 0f
        padPower = pwr
        padDpadX = event.getAxisValue(MotionEvent.AXIS_HAT_X)
        padDpadY = event.getAxisValue(MotionEvent.AXIS_HAT_Y)
        if (sqrt(padStickX * padStickX + padStickY * padStickY) > 0.2f || abs(padPower) > 0.1f ||
            abs(padDpadX) > 0.5f || abs(padDpadY) > 0.5f) {
            style = lastPadStyle
        }
        return true
    }

    fun read(dt: Float): Frame {
        val nintendo = lastPadStyle == ControlStyle.NINTENDO
        val pad = Buttons(
            bottom = heldPadButtons.contains(if (nintendo) KeyEvent.KEYCODE_BUTTON_B else KeyEvent.KEYCODE_BUTTON_A),
            right = heldPadButtons.contains(if (nintendo) KeyEvent.KEYCODE_BUTTON_A else KeyEvent.KEYCODE_BUTTON_B),
            left = heldPadButtons.contains(if (nintendo) KeyEvent.KEYCODE_BUTTON_Y else KeyEvent.KEYCODE_BUTTON_X),
            top = heldPadButtons.contains(if (nintendo) KeyEvent.KEYCODE_BUTTON_X else KeyEvent.KEYCODE_BUTTON_Y),
            menu = heldPadButtons.contains(KeyEvent.KEYCODE_BUTTON_START) || heldPadButtons.contains(KeyEvent.KEYCODE_BUTTON_SELECT),
            padLeft = heldPadButtons.contains(KeyEvent.KEYCODE_DPAD_LEFT) || padDpadX < -0.5f,
            padRight = heldPadButtons.contains(KeyEvent.KEYCODE_DPAD_RIGHT) || padDpadX > 0.5f,
            padUp = heldPadButtons.contains(KeyEvent.KEYCODE_DPAD_UP) || padDpadY < -0.5f,
            padDown = heldPadButtons.contains(KeyEvent.KEYCODE_DPAD_DOWN) || padDpadY > 0.5f
        )
        val padRudder = (if (heldPadButtons.contains(KeyEvent.KEYCODE_BUTTON_R1)) 1f else 0f) -
            (if (heldPadButtons.contains(KeyEvent.KEYCODE_BUTTON_L1)) 1f else 0f)

        fun on(vararg codes: Int): Boolean = codes.any { heldKeys.contains(it) || tappedKeys.contains(it) }
        val wx = if (typing) 0f else ((if (on(KeyEvent.KEYCODE_D)) 1f else 0f) - (if (on(KeyEvent.KEYCODE_A)) 1f else 0f))
        val wy = if (typing) 0f else ((if (on(KeyEvent.KEYCODE_S)) 1f else 0f) - (if (on(KeyEvent.KEYCODE_W)) 1f else 0f))
        kx = moveKeyStick(kx, wx, dt)
        ky = moveKeyStick(ky, wy, dt)
        val keyRudder = (if (on(KeyEvent.KEYCODE_DPAD_RIGHT)) 1f else 0f) - (if (on(KeyEvent.KEYCODE_DPAD_LEFT)) 1f else 0f)
        val keyPower = (if (on(KeyEvent.KEYCODE_DPAD_UP)) 1f else 0f) - (if (on(KeyEvent.KEYCODE_DPAD_DOWN)) 1f else 0f)
        val key = Buttons(
            bottom = !typing && on(KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT),
            right = !typing && on(KeyEvent.KEYCODE_SPACE),
            left = !typing && on(KeyEvent.KEYCODE_M),
            top = !typing && on(KeyEvent.KEYCODE_C),
            menu = on(KeyEvent.KEYCODE_ESCAPE) || (!typing && on(KeyEvent.KEYCODE_P)),
            padLeft = on(KeyEvent.KEYCODE_DPAD_LEFT),
            padRight = on(KeyEvent.KEYCODE_DPAD_RIGHT),
            padUp = on(KeyEvent.KEYCODE_DPAD_UP),
            padDown = on(KeyEvent.KEYCODE_DPAD_DOWN)
        )
        val goKey = on(KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER)
        tappedKeys.clear()

        val chars: List<Char>
        val bs: Boolean
        synchronized(typedChars) {
            chars = if (typedChars.isEmpty()) emptyList() else ArrayList(typedChars)
            typedChars.clear()
            bs = backspaced
            backspaced = false
        }

        val dpadMenuX = (if (pad.padRight || key.padRight) 1f else 0f) - (if (pad.padLeft || key.padLeft) 1f else 0f)
        val dpadMenuY = (if (pad.padDown || key.padDown) 1f else 0f) - (if (pad.padUp || key.padUp) 1f else 0f)
        val menuX = (padStickX + dpadMenuX + wx).coerceIn(-1f, 1f)
        val menuY = (padStickY + dpadMenuY + wy).coerceIn(-1f, 1f)

        fun edge(pn: Boolean, po: Boolean, kn: Boolean, ko: Boolean) = (pn && !po) || (kn && !ko)
        val f = Frame(
            style = style,
            stickX = (padStickX + kx).coerceIn(-1f, 1f),
            stickY = (padStickY + ky).coerceIn(-1f, 1f),
            rudder = (padRudder + keyRudder).coerceIn(-1f, 1f),
            power = (padPower + keyPower).coerceIn(-1f, 1f),
            menuX = menuX,
            menuY = menuY,
            pressed = Buttons(
                bottom = edge(pad.bottom, oldPad.bottom, key.bottom, oldKey.bottom),
                right = edge(pad.right, oldPad.right, key.right, oldKey.right),
                left = edge(pad.left, oldPad.left, key.left, oldKey.left),
                top = edge(pad.top, oldPad.top, key.top, oldKey.top),
                menu = edge(pad.menu, oldPad.menu, key.menu, oldKey.menu),
                padLeft = edge(pad.padLeft, oldPad.padLeft, key.padLeft, oldKey.padLeft),
                padRight = edge(pad.padRight, oldPad.padRight, key.padRight, oldKey.padRight),
                padUp = edge(pad.padUp, oldPad.padUp, key.padUp, oldKey.padUp),
                padDown = edge(pad.padDown, oldPad.padDown, key.padDown, oldKey.padDown)
            ),
            go = (goKey && !oldGo) || (pad.bottom && !oldPad.bottom),
            back = (key.menu && !oldKey.menu) || (pad.right && !oldPad.right),
            typed = chars,
            backspace = bs
        )
        oldPad = pad
        oldKey = key
        oldGo = goKey
        return f
    }

    private fun detectPadStyle(dev: InputDevice?) {
        val name = dev?.name ?: ""
        lastPadStyle = when {
            name.contains("Switch", true) || name.contains("Joy-Con", true) || name.contains("Nintendo", true) -> ControlStyle.NINTENDO
            name.contains("DualSense", true) || name.contains("DualShock", true) || name.contains("Wireless Controller", true) || name.contains("PlayStation", true) -> ControlStyle.PLAYSTATION
            else -> ControlStyle.XBOX
        }
    }

    private fun isHandledGamepadKey(k: Int) = k in setOf(
        KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_BUTTON_Y,
        KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_BUTTON_R1, KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_BUTTON_SELECT,
        KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN
    )

    private fun isHandledKeyboardKey(k: Int) = k in setOf(
        KeyEvent.KEYCODE_W, KeyEvent.KEYCODE_A, KeyEvent.KEYCODE_S, KeyEvent.KEYCODE_D,
        KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT,
        KeyEvent.KEYCODE_SPACE, KeyEvent.KEYCODE_SHIFT_LEFT, KeyEvent.KEYCODE_SHIFT_RIGHT,
        KeyEvent.KEYCODE_M, KeyEvent.KEYCODE_C, KeyEvent.KEYCODE_P, KeyEvent.KEYCODE_ESCAPE,
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER
    )

    private fun deadZone(x: Float, y: Float): FloatArray {
        val l = sqrt(x * x + y * y)
        val dead = 0.1f
        if (l < dead) return floatArrayOf(0f, 0f)
        val s = min(1f, (l - dead) / (0.95f - dead)) / l
        return floatArrayOf(x * s, y * s)
    }

    private fun moveKeyStick(v: Float, want: Float, dt: Float): Float {
        val back = (want == 0f) || (v * want < 0f)
        if (back) {
            val n = max(0f, abs(v) - dt / 0.14f)
            return if (v < 0f) -n else n
        }
        return if (v < want) min(want, v + dt / 0.32f) else max(want, v - dt / 0.32f)
    }
}
