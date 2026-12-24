import AVFoundation
import CoreAudio

/// Everything is synthesised, then held at 11 kHz for the crunchy sample-playback sound of the era.
final class AudioEngine {
    enum Tone { case none, tracked, launch, pullUp }
    var muted = false
    // Written by the game thread and read by the audio thread; single words, so a stale read is harmless.
    var engineLevel: Float = 0
    var afterburner: Float = 0
    var tone = Tone.none
    var rain: Float = 0
    /// Level and pitch of each missile's hiss, in pairs.
    static let voices = 3
    private let hiss: UnsafeMutablePointer<Float> = {
        let p = UnsafeMutablePointer<Float>.allocate(capacity: voices * 2); p.initialize(repeating: 0, count: voices * 2); return p
    }()
    deinit { hiss.deallocate() }
    func setHiss(_ i: Int, _ level: Float, _ pitch: Float) { hiss[i * 2 + 1] = pitch; hiss[i * 2] = level }
    private var boomTrigger: Float = 0
    private var clickTrigger: Float = 0
    private let engine = AVAudioEngine()

    func boom(_ v: Float) { boomTrigger = max(boomTrigger, v) }
    func click() { clickTrigger = 1 }
    func silence() { engineLevel = 0; afterburner = 0; tone = .none; rain = 0; for i in 0..<AudioEngine.voices { hiss[i * 2] = 0 } }

    /// Audio session setup can stall for a while, so it stays off the main thread.
    private let queue = DispatchQueue(label: "audio.setup")
    func start() { queue.async { self.startNow() } }
    private func startNow() {
        guard !engine.isRunning else { return }
        try? AVAudioSession.sharedInstance().setCategory(.ambient)
        try? AVAudioSession.sharedInstance().setActive(true)
        if engine.attachedNodes.count < 3 { attach() }
        try? engine.start()
    }
    func stop() { queue.async { self.engine.pause() } }

    private func attach() {
        let rate = 44100.0
        guard let fmt = AVAudioFormat(standardFormatWithSampleRate: rate, channels: 1) else { return }
        var seed: UInt32 = 22222, hold: Float = 0, count = 0, t: Float = 0
        var lp: Float = 0, lp2: Float = 0, boomLP: Float = 0, boom: Float = 0, click: Float = 0
        var level: Float = 0, ab: Float = 0, ph1: Float = 0, ph2: Float = 0, whine: Float = 0
        var v0 = HissVoice(), v1 = HissVoice(), v2 = HissVoice()
        let dt = Float(4 / rate)
        let node = AVAudioSourceNode(format: fmt) { [weak self] _, _, frames, list in
            let out = UnsafeMutableAudioBufferListPointer(list)[0].mData!.assumingMemoryBound(to: Float.self)
            guard let s = self else { return noErr }
            for i in 0..<Int(frames) {
                if count % 4 == 0 {
                    seed = seed &* 1664525 &+ 1013904223
                    let n = Float(seed >> 16) / 32768 - 1
                    level += (s.engineLevel - level) * 0.0008; ab += (s.afterburner - ab) * 0.0006
                    if s.boomTrigger > 0 { boom = max(boom, s.boomTrigger); s.boomTrigger = 0 }
                    if s.clickTrigger > 0 { click = 1; s.clickTrigger = 0 }
                    lp += (n - lp) * (0.08 + 0.2 * level); lp2 += (n - lp2) * 0.03
                    whine += (500 + 1500 * level) * dt; whine -= floorf(whine)
                    var x = lp * 0.22 * level + lp2 * 0.9 * ab + sinf(whine * 2 * .pi) * 0.012 * level
                    x += (n - lp) * 0.05 * s.rain
                    let h = s.hiss
                    x += (v0.next(n, level: h[0], pitch: h[1]) + v1.next(n, level: h[2], pitch: h[3]) + v2.next(n, level: h[4], pitch: h[5])) * 0.5
                    boomLP += (n - boomLP) * (0.02 + 0.12 * boom)
                    x += boomLP * boom * 1.6; boom *= 0.99985
                    if boom < 0.01 { boom = 0 }
                    x += (n * 0.2 + sinf(t * 2 * .pi * 110) * 0.3) * click; click *= 0.9985
                    t += dt; if t > 60 { t = 0 }
                    var f: Float = 0, gate: Float = 1
                    switch s.tone {
                    case .none: gate = 0
                    case .tracked: f = 780; gate = (t * 3).truncatingRemainder(dividingBy: 1) < 0.3 ? 0.5 : 0
                    case .launch: f = (t * 9).truncatingRemainder(dividingBy: 1) < 0.5 ? 1250 : 880
                    case .pullUp: f = 420 + 500 * (t * 2.5).truncatingRemainder(dividingBy: 1)
                    }
                    ph1 += f * dt; ph1 -= floorf(ph1)
                    ph2 = ph1 < 0.5 ? 1 : -1
                    x += ph2 * 0.07 * gate
                    hold = s.muted ? 0 : max(-0.9, min(0.9, (x * 128).rounded() / 128))
                }
                count &+= 1
                out[i] = hold
            }
            return noErr
        }
        engine.attach(node)
        engine.connect(node, to: engine.mainMixerNode, format: fmt)
        engine.mainMixerNode.outputVolume = 0.8
    }
}
