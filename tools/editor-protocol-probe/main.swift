import Foundation
import CoreMIDI
import CoreFoundation

// Minimal rbox95 web-editor protocol client over CoreMIDI (USB).
//
// Build (macOS, Swift + CoreMIDI are enough; no Python MIDI libraries):
//   swiftc -O -o /tmp/wxprobe tools/editor-protocol-probe/main.swift
//
// Usage: wxprobe <scenario> [args...]
//   info                    hello + chain + presets + packs (read-only)
//   load <slot0>            load preset slot, then chain (mutates live chain)
//   add <packPos> <pos>     add pack, chain now + poll 250ms x16
//   addq <packPos> <pos>    add pack, then chain once (no fault polling)
//   remove <idx>            remove fx, then chain
//   poll <count>            poll chain count times every 250ms
//   enabled <idx> <0|1>     set enabled
//   model <idx> <pos>       set model
//   cpu                     last device-recorded CPU % + cpu_max (read-only), then poll
//
// Pack indexes are the GET_PACKS catalog indexes (the five factory engines
// first, then installed packs); positions are 0-based chain positions and
// must be <= the current effect count (append = count). Preset slots are
// 0-based here: PATCH 12 is slot 11. Mutating scenarios change the live
// chain only; this tool never saves a preset.

let lock = NSLock()
var received: [Data] = []
var rxBuf: [UInt8] = []
var waiters: [(id: Int, fn: (Data) -> Bool)] = []
var waiterSeq = 0

func epName(_ ep: MIDIEndpointRef) -> String {
    var str: Unmanaged<CFString>?
    let err = MIDIObjectGetStringProperty(ep, kMIDIPropertyDisplayName, &str)
    if err == noErr, let s = str?.takeRetainedValue() {
        return s as String
    }
    return "?"
}

var client = MIDIClientRef(0)
var inPort = MIDIPortRef(0)
var outPort = MIDIPortRef(0)
var destEP = MIDIEndpointRef(0)

// CoreMIDI splits long SysEx replies across several MIDIPackets (each
// packet's data is at most 256 bytes), so reassemble here until the buffer
// starts with F0 and ends with F7, exactly like the editor's Client.
let readProc: MIDIReadProc = { pktList, _, _ in
    var pkt = pktList.pointee.packet
    let n = Int(pktList.pointee.numPackets)
    for _ in 0..<n {
        let len = Int(pkt.length)
        let dataPtr = withUnsafeBytes(of: &pkt.data) { $0.baseAddress!.assumingMemoryBound(to: UInt8.self) }
        let pktBytes = [UInt8](UnsafeRawBufferPointer(start: dataPtr, count: len))
        rxBuf += pktBytes
        guard rxBuf.first == 0xf0, rxBuf.last == 0xf7 else {
            if rxBuf.first != 0xf0 { rxBuf = [] }
            pkt = MIDIPacketNext(&pkt).pointee
            continue
        }
        let d = Data(rxBuf); rxBuf = []
        lock.lock()
        received.append(d)
        let ws = waiters.map { $0.fn }
        lock.unlock()
        for w in ws { _ = w(d) }
        pkt = MIDIPacketNext(&pkt).pointee
    }
}

func setup() -> Bool {
    var err = MIDIClientCreate("wxtest" as CFString, nil, nil, &client)
    guard err == noErr else { print("MIDIClientCreate err \(err)"); return false }
    err = MIDIInputPortCreate(client, "in" as CFString, readProc, nil, &inPort)
    guard err == noErr else { print("MIDIInputPortCreate err \(err)"); return false }
    err = MIDIOutputPortCreate(client, "out" as CFString, &outPort)
    guard err == noErr else { print("MIDIOutputPortCreate err \(err)"); return false }

    var srcEP = MIDIEndpointRef(0)
    let nSrc = MIDIGetNumberOfSources()
    let nDst = MIDIGetNumberOfDestinations()
    print("sources=\(nSrc) destinations=\(nDst)")
    for i in 0..<max(nSrc, nDst) {
        if i < nSrc {
            let ep = MIDIGetSource(i)
            print("SRC \(i): \(epName(ep))")
            if srcEP == 0 && epName(ep).lowercased().contains("resona") { srcEP = ep }
        }
        if i < nDst {
            let ep = MIDIGetDestination(i)
            print("DST \(i): \(epName(ep))")
            if destEP == 0 && epName(ep).lowercased().contains("resona") { destEP = ep }
        }
    }
    if srcEP == 0 && nSrc > 0 { srcEP = MIDIGetSource(0) }
    if destEP == 0 && nDst > 0 { destEP = MIDIGetDestination(0) }
    guard srcEP != 0 && destEP != 0 else { print("no endpoints"); return false }
    err = MIDIPortConnectSource(inPort, srcEP, nil)
    guard err == noErr else { print("connect err \(err)"); return false }
    print("using src=\(epName(srcEP)) dst=\(epName(destEP))")
    return true
}

func sendBytes(_ bytes: [UInt8]) {
    // Build MIDIPacketList with one packet. On this SDK the first packet is
    // at offset 4 (not 8) and MIDIPacket.length is UInt16; use
    // MemoryLayout offsets rather than hard-coding either.
    let pktSize = MemoryLayout<MIDIPacket>.size
    let listSize = MemoryLayout<MIDIPacketList>.size + pktSize // generous
    var buf = [UInt8](repeating: 0, count: listSize)
    buf.withUnsafeMutableBufferPointer { bp in
        let base = UnsafeMutableRawPointer(bp.baseAddress!)
        let list = base.assumingMemoryBound(to: MIDIPacketList.self)
        list.pointee.numPackets = 1
        let pktPtr = base.advanced(by: MemoryLayout<MIDIPacketList>.offset(of: \.packet)!).assumingMemoryBound(to: MIDIPacket.self)
        pktPtr.pointee.timeStamp = 0
        pktPtr.pointee.length = UInt16(bytes.count)
        let dataOff = MemoryLayout<MIDIPacket>.offset(of: \.data)!
        let dataPtr = UnsafeMutableRawPointer(pktPtr).advanced(by: dataOff).assumingMemoryBound(to: UInt8.self)
        for (i, b) in bytes.enumerated() { dataPtr[i] = b }
        let serr = MIDISend(outPort, destEP, list)
        if serr != noErr { print("MIDISend len=\(bytes.count) err=\(serr)") }
    }
}

// ---- protocol helpers (mirror editor/index.html) ----
func encU32(_ v: UInt32) -> [UInt8] {
    var v = v; var o: [UInt8] = []
    for _ in 0..<5 { o.append(UInt8(v & 0x7f)); v >>= 7 }
    return o
}
struct Reader {
    let b: [UInt8]; var at = 0
    mutating func u8() -> UInt8 { defer { at += 1 }; return b[at] }
    mutating func u32() -> UInt32 { var v: UInt32 = 0; for i in 0..<5 { v |= UInt32(u8()) << (7 * i) }; return v }
    mutating func i32() -> Int32 { Int32(bitPattern: u32()) }
    mutating func f32() -> Float { Float(bitPattern: u32()) }
    mutating func str() -> String {
        let n = Int(u8()); let s = String(bytes: b[at..<(at+n)], encoding: .ascii) ?? "?"; at += n; return s
    }
    var remaining: Int { b.count - at }
}

var seqCounter: UInt8 = 0
func request(cmd: UInt8, args: [UInt8] = [], timeout: Double = 4.0) -> (status: UInt8, payload: [UInt8])? {
    seqCounter = (seqCounter &+ 1) & 0x7f
    let seq = seqCounter
    let sem = DispatchSemaphore(value: 0)
    var result: (UInt8, [UInt8])? = nil
    let pred: (Data) -> Bool = { d in
        let m = [UInt8](d)
        guard m.count >= 7, m[0] == 0xf0, m[1] == 0x7d, m[2] == 0x42, m[3] == 0x33,
              m[m.count-1] == 0xf7, m[4] == (cmd | 0x40), m[5] == seq else { return false }
        result = (m[6], Array(m[7..<(m.count-1)]))
        sem.signal()
        return true
    }
    lock.lock(); waiterSeq += 1; let wid = waiterSeq; waiters.append((wid, pred)); lock.unlock()
    var frame: [UInt8] = [0xf0, 0x7d, 0x42, 0x33, cmd, seq]
    frame += args; frame.append(0xf7)
    sendBytes(frame)
    if sem.wait(timeout: .now() + timeout) == .timedOut {
        lock.lock(); waiters.removeAll { $0.id == wid }; lock.unlock()
        print("TIMEOUT cmd=0x\(String(cmd, radix: 16)) seq=\(seq)")
        return nil
    }
    lock.lock(); waiters.removeAll { $0.id == wid }; lock.unlock()
    return result
}

struct FxHead { var kind: UInt8 = 0, engine: UInt8 = 0, variant: UInt8 = 0, enabled = false, missing = false, fault = false; var modelPos: Int32 = 0; var paramCount: UInt8 = 0; var title = "" }

func getChain(label: String) -> (heads: [FxHead], slot: UInt8, dirty: Bool, scene: UInt8?, mask: UInt8?) {
    guard let r = request(cmd: 0x02) else { print("GET_CHAIN no reply"); exit(1) }
    guard r.status == 0 else { print("GET_CHAIN status \(r.status)"); exit(1) }
    var rd = Reader(b: r.payload)
    let count = rd.u8(); let bypass = rd.u8(); let slot = rd.u8(); let dirty = rd.u8() != 0; let vol = rd.u8()
    var heads: [FxHead] = []
    for _ in 0..<count {
        var h = FxHead()
        h.kind = rd.u8(); h.engine = rd.u8(); h.variant = rd.u8(); h.enabled = rd.u8() != 0
        h.missing = rd.u8() != 0; h.fault = rd.u8() != 0; h.modelPos = rd.i32(); h.paramCount = rd.u8(); h.title = rd.str()
        heads.append(h)
    }
    var scene: UInt8? = nil, mask: UInt8? = nil
    if rd.remaining >= 2 { scene = rd.u8(); mask = rd.u8() }
    let desc = heads.enumerated().map { "\($0.offset)=\($0.element.title)[k\($0.element.kind) e\($0.element.engine) en=\($0.element.enabled ? 1:0) miss=\($0.element.missing ? 1:0) FAULT=\($0.element.fault ? 1:0) model=\($0.element.modelPos) p=\($0.element.paramCount)]" }.joined(separator: " ")
    print("\(label): count=\(count) bypass=\(bypass) slot=\(slot) dirty=\(dirty ? 1:0) vol=\(vol) scene=\(scene.map(String.init) ?? "-") mask=\(mask.map(String.init) ?? "-")")
    print("  \(desc)")
    return (heads, slot, dirty, scene, mask)
}

func getPacks() -> [(state: UInt8, label: String)] {
    var rows: [(UInt8, String)] = []
    var start: UInt32 = 0
    while true {
        var args = encU32(start); args += encU32(16)
        guard let r = request(cmd: 0x09, args: args) else { print("GET_PACKS timeout"); exit(1) }
        guard r.status == 0 else { print("GET_PACKS status \(r.status)"); exit(1) }
        var rd = Reader(b: r.payload)
        let st = rd.u32(); let total = rd.u32()
        guard st == start else { print("pack page mismatch"); exit(1) }
        while rd.remaining > 0 { rows.append((rd.u8(), rd.str())) }
        start += 16
        if start >= total { break }
    }
    return rows
}

func getPresets() {
    guard let r = request(cmd: 0x0d) else { print("GET_PRESETS timeout"); exit(1) }
    var rd = Reader(b: r.payload)
    let slot = rd.u8(), dirty = rd.u8(), count = rd.u8()
    print("presets: active=\(slot) dirty=\(dirty) count=\(count)")
    for i in 0..<Int(count) {
        let used = rd.u8(), name = rd.str()
        print("  slot \(i) (PATCH \(i+1)): used=\(used) name='\(name)'")
    }
}

func statusLabel(_ s: UInt8) -> String {
    switch s {
    case 0: return "OK"
    case 1: return "ARG"
    case 2: return "CONFIRM"
    case 3: return "FAILED"
    case 4: return "NO_MEM"
    case 5: return "CPU"
    case 6: return "FULL"
    default: return "status\(s)"
    }
}

func cmdU32(_ cmd: UInt8, _ args: [UInt8], _ label: String) -> (UInt8, [UInt8])? {
    guard let r = request(cmd: cmd, args: args) else { print("\(label): timeout"); return nil }
    print("\(label): status=\(r.status) (\(statusLabel(r.status))) payload=\(r.payload)")
    return r
}

func argU32(_ args: [String], _ i: Int, _ name: String) -> UInt32 {
    guard i < args.count, let v = UInt32(args[i]) else {
        print("usage: wxprobe <scenario> ... -- missing/invalid \(name)")
        exit(2)
    }
    return v
}
func argI32(_ args: [String], _ i: Int, _ name: String) -> Int32 {
    guard i < args.count, let v = Int32(args[i]) else {
        print("usage: wxprobe <scenario> ... -- missing/invalid \(name)")
        exit(2)
    }
    return v
}

func run() {
    guard setup() else { exit(2) }
    let args = CommandLine.arguments
    let scenario = args.count > 1 ? args[1] : "info"
    // hello
    if let r = request(cmd: 0x01) {
        var rd = Reader(b: r.payload)
        let proto = rd.u32(); let appId = rd.str(); let ver = rd.str(); let nm = rd.str()
        print("HELLO status=\(r.status) proto=\(proto) id=\(appId) ver=\(ver) name=\(nm)")
    }
    switch scenario {
    case "info":
        _ = getChain(label: "chain")
        getPresets()
        let packs = getPacks()
        for (i, p) in packs.enumerated() { print("pack \(i): state=\(p.state) label='\(p.label)'") }
    case "load":
        let slot = argU32(args, 2, "slot0")
        _ = cmdU32(0x0e, encU32(slot) /* i32 same encoding for small positive */, "LOAD_PRESET")
        _ = getChain(label: "chain-after-load")
    case "add":
        let pack = argU32(args, 2, "packPos"); let pos = argU32(args, 3, "pos")
        var a = encU32(pack); a += encU32(pos)
        let t0 = Date()
        if let r = cmdU32(0x0a, a, "ADD_PACK") {
            print("add reply at +\(Date().timeIntervalSince(t0))s status=\(r.0) (\(statusLabel(r.0)))")
        }
        _ = getChain(label: "chain-immediate")
        for i in 0..<16 {
            Thread.sleep(forTimeInterval: 0.25)
            _ = getChain(label: "chain+\(i)")
        }
    case "addq":
        let pack = argU32(args, 2, "packPos"); let pos = argU32(args, 3, "pos")
        var a = encU32(pack); a += encU32(pos)
        _ = cmdU32(0x0a, a, "ADD_PACK")
        _ = getChain(label: "chain-after-addq")
    case "remove":
        let idx = argU32(args, 2, "idx")
        _ = cmdU32(0x0b, encU32(idx), "REMOVE_FX")
        _ = getChain(label: "chain-after-remove")
    case "enabled":
        let idx = argU32(args, 2, "idx"); let on = argU32(args, 3, "0|1")
        var a = encU32(idx); a += encU32(on)
        _ = cmdU32(0x05, a, "SET_ENABLED")
        _ = getChain(label: "chain-after-enabled")
    case "model":
        let idx = argU32(args, 2, "idx"); let p = argI32(args, 3, "modelPos")
        var a = encU32(idx); a += encU32(UInt32(bitPattern: p))
        _ = cmdU32(0x06, a, "SET_MODEL")
        _ = getChain(label: "chain-after-model")
        for i in 0..<8 {
            Thread.sleep(forTimeInterval: 0.25)
            _ = getChain(label: "chain+\(i)")
        }
    case "cpu":
        if let r = cmdU32(0x1e, [], "GET_CPU") {
            var rd = Reader(b: r.1)
            let pct = rd.i32()
            let cpuMax = rd.u8()
            print("CPU: \(pct < 0 ? "none recorded" : "\(pct)%") cpu_max=\(cpuMax)")
        }
    case "poll":
        let n = Int(args[2]) ?? 8
        for i in 0..<n {
            _ = getChain(label: "poll\(i)")
            Thread.sleep(forTimeInterval: 0.25)
        }
    default:
        print("unknown scenario \(scenario)")
    }
    print("DONE")
    exit(0)
}

// CoreMIDI delivers input-port callbacks on the main run loop, so run the
// scenario on a background queue and keep the main thread in CFRunLoopRun()
// for the process lifetime (run() exits the process when done).
DispatchQueue.global().async { run() }
CFRunLoopRun()
