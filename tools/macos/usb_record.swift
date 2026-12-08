// Records a macOS input device to a 16-bit WAV, exactly as Core Audio delivers it (the USB plan's step 2, E184).
// ffmpeg's AVFoundation input dropped and reordered Core Audio's 512-frame buffers, so it couldn't judge the OP-1's
// stream; this takes every buffer from AVAudioEngine's input tap, in order, and counts any it was told it missed.
//
//   xcrun swiftc -O tools/macos/usb_record.swift -o build/usb_record
//   build/usb_record "JimOS" 10 out.wav        # device name (a part of it), seconds, output
//
// Its last line: "first sample at host seconds S", the host clock (mach_absolute_time in seconds, Python's
// time.clock_gettime(time.CLOCK_UPTIME_RAW)) of the first sample, for lining the sound up with something else.
import AVFoundation
import CoreAudio
import Foundation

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

let args = CommandLine.arguments
guard args.count == 4, let seconds = Double(args[2]) else {
    FileHandle.standardError.write("usage: usb_record DEVICE SECONDS OUT.wav\n".data(using: .utf8)!)
    exit(2)
}
guard let device = devices().first(where: { name($0).contains(args[1]) }) else {
    FileHandle.standardError.write("no input device named like \(args[1])\n".data(using: .utf8)!)
    exit(1)
}
let engine = AVAudioEngine()
let input = engine.inputNode
var id = device
guard let unit = input.audioUnit,
      AudioUnitSetProperty(unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &id,
                           UInt32(MemoryLayout<AudioDeviceID>.size)) == noErr else {
    FileHandle.standardError.write("couldn't select \(name(device))\n".data(using: .utf8)!)
    exit(1)
}
let format = input.inputFormat(forBus: 0)
let rate = format.sampleRate
let channels = Int(format.channelCount)
let wanted = Int(seconds * rate)
var samples = [Int16]()
samples.reserveCapacity(min(wanted, Int(600 * rate)) * channels) // a long limit (until Ctrl-C) grows as it goes
var discontinuities = 0
var lastEnd: AVAudioFramePosition = -1
var firstHost = -1.0
let done = DispatchSemaphore(value: 0)
input.installTap(onBus: 0, bufferSize: 512, format: format) { buffer, time in
    let n = Int(buffer.frameLength)
    if firstHost < 0 && time.isHostTimeValid { firstHost = AVAudioTime.seconds(forHostTime: time.hostTime) }
    if lastEnd >= 0 && time.sampleTime != lastEnd { discontinuities += 1 }
    lastEnd = time.sampleTime + AVAudioFramePosition(n)
    guard let data = buffer.floatChannelData, samples.count < wanted * channels else { return }
    for i in 0..<n {
        for c in 0..<channels {
            let v = (data[c][i] * 32768).rounded()
            samples.append(Int16(max(-32768, min(32767, v))))
        }
    }
    if samples.count >= wanted * channels { done.signal() }
}
do { try engine.start() } catch {
    FileHandle.standardError.write("couldn't start: \(error)\n".data(using: .utf8)!)
    exit(1)
}
// SIGINT (the terminal's Ctrl-C) or SIGTERM: stop early, keeping what was recorded.
signal(SIGINT, SIG_IGN)
signal(SIGTERM, SIG_IGN)
let stoppers = [SIGINT, SIGTERM].map { sig -> DispatchSourceSignal in
    let source = DispatchSource.makeSignalSource(signal: sig, queue: .global())
    source.setEventHandler { done.signal() }
    source.resume()
    return source
}
_ = done.wait(timeout: .now() + seconds + 5)
engine.stop()
input.removeTap(onBus: 0)
samples = Array(samples.prefix(wanted * channels))
var wav = Data()
func u32(_ v: UInt32) { var x = v.littleEndian; wav.append(Data(bytes: &x, count: 4)) }
func u16(_ v: UInt16) { var x = v.littleEndian; wav.append(Data(bytes: &x, count: 2)) }
wav.append("RIFF".data(using: .ascii)!); u32(UInt32(36 + samples.count * 2))
wav.append("WAVEfmt ".data(using: .ascii)!); u32(16); u16(1); u16(UInt16(channels)); u32(UInt32(rate))
u32(UInt32(rate) * UInt32(channels) * 2); u16(UInt16(channels * 2)); u16(16)
wav.append("data".data(using: .ascii)!); u32(UInt32(samples.count * 2))
samples.withUnsafeBufferPointer { wav.append(Data(buffer: $0)) }
try! wav.write(to: URL(fileURLWithPath: args[3]))
print("\(name(device)): \(samples.count / channels) frames at \(Int(rate)) Hz, \(channels) channels; " +
      "Core Audio's time jumped \(discontinuities) times")
print(String(format: "first sample at host seconds %.6f", firstHost))
