// The unit live on this Mac (`jimos watch`, tools/device_watch.py): its screen in a window, its sound on the Mac's
// output. The screen comes on stdin as the screen stream's frames (E188, E190: "JSCR", number, time, width, height,
// then RGB565 column by column), written there by device_watch.py as they arrive; the sound from the unit's USB audio
// input (E184), passed to the default output through a short ring (two AVAudioEngines: one reads the input device,
// one plays to the default output).
//
//   xcrun swiftc -O tools/macos/usb_watch.swift -o build/usb_watch
//   build/usb_watch "JimOS" [--scale N] [--no-sound] [--png LAST.png]   # frames on stdin; ends at their end or
//                                                                          # when closed; --png keeps the last
//   build/usb_watch "JimOS" --no-screen                                  # the sound alone, no window, until stdin
//                                                                          # closes
import AppKit
import AVFoundation
import CoreAudio
import Foundation

func fail(_ text: String) -> Never {
    FileHandle.standardError.write("usb_watch: \(text)\n".data(using: .utf8)!)
    exit(1)
}

func devices() -> [AudioDeviceID] {
    var address = AudioObjectPropertyAddress(mSelector: kAudioHardwarePropertyDevices,
                                             mScope: kAudioObjectPropertyScopeGlobal,
                                             mElement: kAudioObjectPropertyElementMain)
    var size: UInt32 = 0
    AudioObjectGetPropertyDataSize(AudioObjectID(kAudioObjectSystemObject), &address, 0, nil, &size)
    var ids = [AudioDeviceID](repeating: 0, count: Int(size) / MemoryLayout<AudioDeviceID>.size)
    AudioObjectGetPropertyData(AudioObjectID(kAudioObjectSystemObject), &address, 0, nil, &size, &ids)
    return ids
}

func name(_ id: AudioDeviceID) -> String {
    var address = AudioObjectPropertyAddress(mSelector: kAudioObjectPropertyName,
                                             mScope: kAudioObjectPropertyScopeGlobal,
                                             mElement: kAudioObjectPropertyElementMain)
    var value: Unmanaged<CFString>?
    var size = UInt32(MemoryLayout<Unmanaged<CFString>?>.size)
    guard AudioObjectGetPropertyData(id, &address, 0, nil, &size, &value) == noErr, let v = value else { return "" }
    return v.takeRetainedValue() as String
}

func defaultOutput() -> AudioDeviceID {
    var address = AudioObjectPropertyAddress(mSelector: kAudioHardwarePropertyDefaultOutputDevice,
                                             mScope: kAudioObjectPropertyScopeGlobal,
                                             mElement: kAudioObjectPropertyElementMain)
    var id = AudioDeviceID(0)
    var size = UInt32(MemoryLayout<AudioDeviceID>.size)
    AudioObjectGetPropertyData(AudioObjectID(kAudioObjectSystemObject), &address, 0, nil, &size, &id)
    return id
}

// MARK: the sound

/// Interleaved stereo frames from the input's thread to the output's. Kept short: past `most` frames the oldest are
/// dropped, so the delay never grows; empty, the output plays silence until `start` frames have gathered again.
final class Ring {
    private var data: [Float]
    private var read = 0, count = 0
    private let lock = NSLock()
    private let capacity: Int
    private let most: Int
    private let start: Int
    private var primed = false
    init(frames: Int, most: Int, start: Int) {
        capacity = frames; self.most = most; self.start = start
        data = [Float](repeating: 0, count: frames * 2)
    }
    func write(_ l: UnsafePointer<Float>, _ r: UnsafePointer<Float>, _ n: Int) {
        lock.lock(); defer { lock.unlock() }
        for i in 0..<n {
            if count == capacity { read = (read + 1) % capacity; count -= 1 }
            let at = (read + count) % capacity
            data[2 * at] = l[i]; data[2 * at + 1] = r[i]
            count += 1
        }
        if count > most { let drop = count - start; read = (read + drop) % capacity; count -= drop }
    }
    func take(_ l: UnsafeMutablePointer<Float>, _ r: UnsafeMutablePointer<Float>, _ n: Int) {
        lock.lock(); defer { lock.unlock() }
        if !primed && count >= start { primed = true }
        for i in 0..<n {
            if primed && count > 0 {
                l[i] = data[2 * read]; r[i] = data[2 * read + 1]
                read = (read + 1) % capacity; count -= 1
            } else {
                l[i] = 0; r[i] = 0
                primed = false
            }
        }
    }
}

var engines: [AVAudioEngine] = []

func startSound(device part: String) {
    guard let device = devices().first(where: { name($0).contains(part) && name($0) != "" }) else {
        print("usb_watch: no input device named like \(part): no sound"); return
    }
    if name(defaultOutput()).contains(part) {
        print("usb_watch: the Mac's output is the unit itself: no sound (it would go round)"); return
    }
    let input = AVAudioEngine()
    var id = device
    guard let unit = input.inputNode.audioUnit,
          AudioUnitSetProperty(unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &id,
                               UInt32(MemoryLayout<AudioDeviceID>.size)) == noErr else {
        print("usb_watch: couldn't select \(name(device)): no sound"); return
    }
    let format = input.inputNode.inputFormat(forBus: 0)
    let rate = format.sampleRate
    let channels = Int(format.channelCount)
    // About 6 ms to start from, at most 40 ms behind: the USB input's buffers are 512 frames (E184).
    let ring = Ring(frames: Int(rate), most: Int(rate * 0.040), start: Int(rate * 0.006) + 512)
    let sink = AVAudioSinkNode { _, frames, list -> OSStatus in
        let buffers = UnsafeMutableAudioBufferListPointer(UnsafeMutablePointer(mutating: list))
        guard buffers.count >= 1, let l = buffers[0].mData?.assumingMemoryBound(to: Float.self) else { return noErr }
        let r = buffers.count >= 2 && channels >= 2 ? buffers[1].mData!.assumingMemoryBound(to: Float.self) : l
        ring.write(l, r, Int(frames))
        return noErr
    }
    input.attach(sink)
    input.connect(input.inputNode, to: sink, format: format)
    let output = AVAudioEngine()
    guard let stereo = AVAudioFormat(standardFormatWithSampleRate: rate, channels: 2) else { return }
    let source = AVAudioSourceNode(format: stereo) { _, _, frames, list -> OSStatus in
        let buffers = UnsafeMutableAudioBufferListPointer(list)
        guard buffers.count == 2, let l = buffers[0].mData?.assumingMemoryBound(to: Float.self),
              let r = buffers[1].mData?.assumingMemoryBound(to: Float.self) else { return noErr }
        ring.take(l, r, Int(frames))
        return noErr
    }
    output.attach(source)
    output.connect(source, to: output.mainMixerNode, format: stereo)
    do {
        try input.start()
        try output.start()
    } catch {
        print("usb_watch: couldn't start the sound (\(error)): no sound"); return
    }
    engines = [input, output]
    print("usb_watch: sound from \(name(device)) (\(Int(rate)) Hz) to \(name(defaultOutput()))")
}

// MARK: the screen

final class Screen: NSView {
    override init(frame: NSRect) {
        super.init(frame: frame)
        wantsLayer = true
        layer?.magnificationFilter = .nearest  // the panel's pixels, square and sharp
        layer?.contentsGravity = .resizeAspect
        layer?.backgroundColor = NSColor.black.cgColor
    }
    required init?(coder: NSCoder) { fatalError() }
    func show(_ image: CGImage) { layer?.contents = image }
}

/// One frame's pixels (RGB565 little-endian, column by column, `height` to a column) as an image.
func image(_ pixels: Data, width: Int, height: Int) -> CGImage? {
    var rgba = [UInt8](repeating: 255, count: width * height * 4)
    pixels.withUnsafeBytes { (p: UnsafeRawBufferPointer) in
        let b = p.bindMemory(to: UInt8.self)
        for x in 0..<width {
            for y in 0..<height {
                let at = (x * height + y) * 2
                let v = Int(b[at]) | Int(b[at + 1]) << 8
                let r = v >> 11, g = (v >> 5) & 0x3F, bl = v & 0x1F
                let o = (y * width + x) * 4
                rgba[o] = UInt8((r << 3) | (r >> 2))
                rgba[o + 1] = UInt8((g << 2) | (g >> 4))
                rgba[o + 2] = UInt8((bl << 3) | (bl >> 2))
            }
        }
    }
    guard let provider = CGDataProvider(data: Data(rgba) as CFData) else { return nil }
    return CGImage(width: width, height: height, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: width * 4,
                   space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipLast.rawValue),
                   provider: provider, decode: nil, shouldInterpolate: false, intent: .defaultIntent)
}

final class Delegate: NSObject, NSApplicationDelegate, NSWindowDelegate {
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
    func applicationWillTerminate(_ notification: Notification) { saveLast() }
}

let args = CommandLine.arguments
guard args.count >= 2 else {
    fail("usage: usb_watch DEVICE [--scale N] [--no-sound] [--png LAST.png] (frames on stdin) | DEVICE --no-screen")
}
let noScreen = args.contains("--no-screen")
var scale = 4
if let i = args.firstIndex(of: "--scale"), i + 1 < args.count, let s = Int(args[i + 1]), s >= 1 { scale = s }
let png = args.firstIndex(of: "--png").flatMap { $0 + 1 < args.count ? args[$0 + 1] : nil }
var last: CGImage? = nil

func saveLast() {
    guard let path = png, let picture = last else { return }
    let rep = NSBitmapImageRep(cgImage: picture)
    try? rep.representation(using: .png, properties: [:])?.write(to: URL(fileURLWithPath: path))
}

let app = NSApplication.shared
if noScreen { // the sound alone: no window, no Dock icon; it plays until stdin closes (device_watch.py's Ctrl-C)
    app.setActivationPolicy(.prohibited)
    startSound(device: args[1])
    Thread {
        while !FileHandle.standardInput.readData(ofLength: 4096).isEmpty {}
        DispatchQueue.main.async { app.terminate(nil) }
    }.start()
    signal(SIGINT, SIG_IGN)
    app.run()
    exit(0)
}
app.setActivationPolicy(.regular)
let delegate = Delegate()
app.delegate = delegate
let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 320 * scale, height: 160 * scale),
                      styleMask: [.titled, .closable, .miniaturizable, .resizable], backing: .buffered, defer: false)
window.title = "JimOS"
window.contentAspectRatio = NSSize(width: 2, height: 1)
window.backgroundColor = .black
let screen = Screen(frame: window.contentLayoutRect)
window.contentView = screen
window.delegate = delegate
window.center()
window.makeKeyAndOrderFront(nil)
app.activate(ignoringOtherApps: true)

if !args.contains("--no-sound") { startSound(device: args[1]) }

// The frames from stdin, on their own thread; each shown as it comes. The title counts them a second.
Thread {
    let input = FileHandle.standardInput
    func read(_ n: Int) -> Data? {
        var out = Data()
        while out.count < n {
            let part = input.readData(ofLength: n - out.count)
            if part.isEmpty { return nil }
            out.append(part)
        }
        return out
    }
    var shown = 0
    var since = Date()
    while let header = read(16) {
        guard header.prefix(4) == Data("JSCR".utf8) else { fail("stdin: not a screen frame") }
        let width = Int(header[12]) | Int(header[13]) << 8
        let height = Int(header[14]) | Int(header[15]) << 8
        guard width > 0, height > 0, width * height <= 1 << 20, let pixels = read(width * height * 2) else { break }
        guard let picture = image(pixels, width: width, height: height) else { continue }
        shown += 1
        let now = Date()
        var title: String? = nil
        if now.timeIntervalSince(since) >= 1 {
            title = String(format: "JimOS — %.0f frames a second", Double(shown) / now.timeIntervalSince(since))
            shown = 0
            since = now
        }
        DispatchQueue.main.async {
            screen.show(picture)
            last = picture
            if let t = title { window.title = t }
        }
    }
    DispatchQueue.main.async { app.terminate(nil) }  // the stream ended
}.start()

signal(SIGINT, SIG_IGN)  // the terminal's Ctrl-C stops device_watch.py, which closes stdin: that ends this
app.run()
