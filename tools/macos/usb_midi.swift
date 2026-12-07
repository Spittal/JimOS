// USB MIDI both ways with a running JimOS image (the USB plan's step 5, E185): listens to the device's MIDI source for
// SECONDS, printing what arrives, and sends it NOTES note-ons and offs (middle C up) on its destination meanwhile.
//
//   xcrun swiftc -O tools/macos/usb_midi.swift -o build/usb_midi
//   build/usb_midi "JimOS" 10 4
import CoreMIDI
import Foundation

func endpointName(_ e: MIDIEndpointRef) -> String {
    var value: Unmanaged<CFString>?
    MIDIObjectGetStringProperty(e, kMIDIPropertyDisplayName, &value)
    return value?.takeRetainedValue() as String? ?? ""
}

let args = CommandLine.arguments
guard args.count == 4, let seconds = Double(args[2]), let notes = Int(args[3]) else {
    FileHandle.standardError.write("usage: usb_midi DEVICE SECONDS NOTES\n".data(using: .utf8)!)
    exit(2)
}
let source = (0..<MIDIGetNumberOfSources()).map { MIDIGetSource($0) }.first { endpointName($0).contains(args[1]) }
let destination = (0..<MIDIGetNumberOfDestinations()).map { MIDIGetDestination($0) }
    .first { endpointName($0).contains(args[1]) }
guard let src = source, let dst = destination else {
    FileHandle.standardError.write("no MIDI source and destination named like \(args[1])\n".data(using: .utf8)!)
    exit(1)
}
var client = MIDIClientRef()
MIDIClientCreateWithBlock("jimos usb_midi" as CFString, &client, nil)
var input = MIDIPortRef()
var received = 0
MIDIInputPortCreateWithProtocol(client, "in" as CFString, ._1_0, &input) { list, _ in
    var packet = list.pointee.packet
    for _ in 0..<list.pointee.numPackets {
        let words = Mirror(reflecting: packet.words).children.prefix(Int(packet.wordCount)).map { $0.value as! UInt32 }
        for w in words {
            received += 1
            print(String(format: "from the OP-1: %08X", w))
        }
        packet = MIDIEventPacketNext(&packet).pointee
    }
}
MIDIPortConnectSource(input, src, nil)
var output = MIDIPortRef()
MIDIOutputPortCreate(client, "out" as CFString, &output)
for n in 0..<notes {
    for status: UInt8 in [0x90, 0x80] {
        var list = MIDIPacketList()
        let packet = MIDIPacketListInit(&list)
        let bytes: [UInt8] = [status, UInt8(60 + n), 100]
        _ = MIDIPacketListAdd(&list, 1024, packet, 0, 3, bytes)
        MIDISend(output, dst, &list)
        Thread.sleep(forTimeInterval: 0.1)
    }
}
print("sent \(notes) note-ons and offs to \(endpointName(dst))")
RunLoop.current.run(until: Date(timeIntervalSinceNow: seconds))
print("received \(received) messages from \(endpointName(src))")
