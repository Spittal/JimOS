// Plays a frame count into a macOS output device (the USB plan's step 3, E186): left the count's low 16 bits, right its
// high, 16-bit values carried exactly as floats (v / 32768). With jimos-os-usbtest and "usb in" chosen on the unit,
// the unit sends back what it took, so recording it (usb_record) and checking (tools/usb_audio_check.py) finds every
// frame lost or repeated on the way in and out.
//
//   xcrun swiftc -O tools/macos/usb_play.swift -o build/usb_play
//   build/usb_play "JimOS" 60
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

func outputChannels(_ id: AudioDeviceID) -> Int {
    var address = AudioObjectPropertyAddress(mSelector: kAudioDevicePropertyStreamConfiguration,
                                             mScope: kAudioDevicePropertyScopeOutput,
                                             mElement: kAudioObjectPropertyElementMain)
    var size: UInt32 = 0
    guard AudioObjectGetPropertyDataSize(id, &address, 0, nil, &size) == noErr, size > 0 else { return 0 }
    let list = UnsafeMutableRawPointer.allocate(byteCount: Int(size), alignment: 16)
    defer { list.deallocate() }
    AudioObjectGetPropertyData(id, &address, 0, nil, &size, list)
    let buffers = UnsafeMutableAudioBufferListPointer(list.assumingMemoryBound(to: AudioBufferList.self))
    return buffers.reduce(0) { $0 + Int($1.mNumberChannels) }
}

let args = CommandLine.arguments
guard args.count == 3, let seconds = Double(args[2]) else {
    FileHandle.standardError.write("usage: usb_play DEVICE SECONDS\n".data(using: .utf8)!)
    exit(2)
}
guard let device = devices().first(where: { name($0).contains(args[1]) && outputChannels($0) > 0 }) else {
    FileHandle.standardError.write("no output device named like \(args[1])\n".data(using: .utf8)!)
    exit(1)
}
let engine = AVAudioEngine()
var id = device
guard let unit = engine.outputNode.audioUnit,
      AudioUnitSetProperty(unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &id,
                           UInt32(MemoryLayout<AudioDeviceID>.size)) == noErr else {
    FileHandle.standardError.write("couldn't select \(name(device))\n".data(using: .utf8)!)
    exit(1)
}
let format = AVAudioFormat(standardFormatWithSampleRate: 44100, channels: 2)!
var count: UInt32 = 0
let source = AVAudioSourceNode(format: format) { _, _, frames, list in
    let buffers = UnsafeMutableAudioBufferListPointer(list)
    let left = buffers[0].mData!.assumingMemoryBound(to: Float.self)
    let right = buffers[1].mData!.assumingMemoryBound(to: Float.self)
    for i in 0..<Int(frames) {
        left[i] = Float(Int16(bitPattern: UInt16(count & 0xFFFF))) / 32768
        right[i] = Float(Int16(bitPattern: UInt16(count >> 16))) / 32768
        count &+= 1
    }
    return noErr
}
engine.attach(source)
engine.connect(source, to: engine.mainMixerNode, format: format)
engine.mainMixerNode.outputVolume = 1
do { try engine.start() } catch {
    FileHandle.standardError.write("couldn't start: \(error)\n".data(using: .utf8)!)
    exit(1)
}
Thread.sleep(forTimeInterval: seconds)
engine.stop()
print("\(name(device)): played \(count) frames")
