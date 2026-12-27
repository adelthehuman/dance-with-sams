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
    var seeker: Float = 0       // the strike missile looking for its target: 0 off, up to 1 for locked
    var guns: Float = 0         // rotary cannon, heard from the jet
    var gunPitch: Float = 1
    var gunFar: Float = 0
    var hush = false            // lets thunder die away when the game is paused or left
    /// Level, pitch and distance filter of each missile's hiss, in threes.
    static let voices = 4
    private let hiss: UnsafeMutablePointer<Float> = {
        let p = UnsafeMutablePointer<Float>.allocate(capacity: voices * 3); p.initialize(repeating: 0, count: voices * 3); return p
    }()
    deinit { hiss.deallocate(); bangs.deallocate(); blasts.deallocate(); claps.deallocate() }
    func setHiss(_ i: Int, _ level: Float, _ pitch: Float, far: Float = 0) { hiss[i * 3 + 2] = Acoustics.openness(far); hiss[i * 3 + 1] = pitch; hiss[i * 3] = level }
    /// Bangs waiting for the audio thread to pick them up: level (0 when free), pitch, distance, and 1 for thunder.
    private static let slots = 8, blastVoices = 5, clapVoices = 3
    private let bangs: UnsafeMutablePointer<Float> = {
        let p = UnsafeMutablePointer<Float>.allocate(capacity: slots * 4); p.initialize(repeating: 0, count: slots * 4); return p
    }()
    private let blasts: UnsafeMutablePointer<BlastVoice> = {
        let p = UnsafeMutablePointer<BlastVoice>.allocate(capacity: blastVoices); p.initialize(repeating: BlastVoice(), count: blastVoices); return p
    }()
    private let claps: UnsafeMutablePointer<ThunderVoice> = {
        let p = UnsafeMutablePointer<ThunderVoice>.allocate(capacity: clapVoices); p.initialize(repeating: ThunderVoice(), count: clapVoices); return p
    }()
    private func post(_ v: Float, _ pitch: Float, _ far: Float, thunder: Bool) {
        // With every slot taken, a louder bang replaces the quietest one waiting.
        let i = (0..<AudioEngine.slots).min { bangs[$0 * 4] < bangs[$1 * 4] }!
        guard bangs[i * 4] < v else { return }
        bangs[i * 4 + 1] = pitch; bangs[i * 4 + 2] = far; bangs[i * 4 + 3] = thunder ? 1 : 0; bangs[i * 4] = v
    }
    /// Audio thread: hands each waiting bang to the quietest voice of its kind.
    private func collect(_ seed: UInt32) {
        for i in 0..<AudioEngine.slots where bangs[i * 4] > 0 {
            let v = bangs[i * 4], pitch = bangs[i * 4 + 1], far = bangs[i * 4 + 2], thunder = bangs[i * 4 + 3] > 0
            bangs[i * 4] = 0
            var k = 0
            if thunder {
                for j in 1..<AudioEngine.clapVoices where claps[j].level < claps[k].level { k = j }
                claps[k].start(v, pitch: pitch, far: far, seed: seed &+ UInt32(i))
            } else {
                for j in 1..<AudioEngine.blastVoices where blasts[j].level < blasts[k].level { k = j }
                if blasts[k].level < v { blasts[k].start(v, pitch: pitch, far: far) }
            }
        }
    }
    private var clickTrigger: Float = 0
    private let engine = AVAudioEngine()

    /// `pitch` is the Doppler shift: a bang ahead is sharper and shorter, one left behind is deeper and longer.
    /// `far` is the distance it was heard from, which dulls it.
    func boom(_ v: Float, pitch: Float = 1, far: Float = 1500) { post(v, pitch, far, thunder: false) }
    func thunder(_ v: Float, pitch: Float, far: Float) { post(v, pitch, far, thunder: true) }
    func click() { clickTrigger = 1 }
    func silence() { hush = true; engineLevel = 0; afterburner = 0; tone = .none; rain = 0; guns = 0; seeker = 0; for i in 0..<AudioEngine.voices { hiss[i * 3] = 0 } }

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
        var lp: Float = 0, lp2: Float = 0, click: Float = 0
        var level: Float = 0, ab: Float = 0, ph1: Float = 0, ph2: Float = 0, whine: Float = 0, gun: Float = 0, gunPhase: Float = 0, gunPitch: Float = 1, gunLP: Float = 0, gunDull: Float = 0
        var beat: Float = 0, ph3: Float = 0
        var v0 = HissVoice(), v1 = HissVoice(), v2 = HissVoice(), v3 = HissVoice()
        let dt = Float(4 / rate)
        let node = AVAudioSourceNode(format: fmt) { [weak self] _, _, frames, list in
            let out = UnsafeMutableAudioBufferListPointer(list)[0].mData!.assumingMemoryBound(to: Float.self)
            guard let s = self else { return noErr }
            s.collect(seed)
            let gunOpen = Acoustics.openness(s.gunFar)
            for i in 0..<Int(frames) {
                if count % 4 == 0 {
                    seed = seed &* 1664525 &+ 1013904223
                    let n = Float(seed >> 16) / 32768 - 1
                    level += (s.engineLevel - level) * 0.0008; ab += (s.afterburner - ab) * 0.0006
                    if s.clickTrigger > 0 { click = 1; s.clickTrigger = 0 }
                    lp += (n - lp) * (0.08 + 0.2 * level); lp2 += (n - lp2) * 0.03
                    whine += (500 + 1500 * level) * dt; whine -= floorf(whine)
                    var x = lp * 0.22 * level + lp2 * 0.9 * ab + sinf(whine * 2 * .pi) * 0.012 * level
                    x += (n - lp) * 0.05 * s.rain
                    // About 70 shots a second run together into one tearing buzz.
                    if gun < 0.001 { gunPitch = s.gunPitch }
                    gun += (s.guns - gun) * 0.012; gunPitch += (s.gunPitch - gunPitch) * 0.004; gunPhase += 70 * gunPitch * dt; gunLP += (n - gunLP) * min(0.95, 0.5 * gunPitch); gunPhase -= floorf(gunPhase)
                    gunDull += ((gunLP * 0.75 + (gunPhase < 0.3 ? 0.6 : -0.25)) * (1 - gunPhase) * gun * 0.75 - gunDull) * gunOpen
                    x += gunDull
                    let h = s.hiss
                    x += (v0.next(n, level: h[0], pitch: h[1], open: h[2]) + v1.next(n, level: h[3], pitch: h[4], open: h[5]) + v2.next(n, level: h[6], pitch: h[7], open: h[8]) + v3.next(n, level: h[9], pitch: h[10], open: h[11])) * 0.5
                    for k in 0..<AudioEngine.blastVoices { x += s.blasts[k].next(n) }
                    for k in 0..<AudioEngine.clapVoices { if s.hush { s.claps[k].hush() }; x += s.claps[k].next(n) }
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
                    // Seeker: beeps that come faster and faster, then one steady note.
                    if s.seeker > 0 {
                        let on = s.seeker >= 1
                        beat += (3 + 11 * s.seeker) * dt; beat -= floorf(beat)
                        ph3 += (on ? 1480 : 1110) * dt; ph3 -= floorf(ph3)
                        if on || beat < 0.5 { x += (ph3 < 0.5 ? 1 : -1) * 0.06 + sinf(ph3 * 2 * .pi) * 0.05 }
                    } else { beat = 0 }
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
