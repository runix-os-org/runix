// mkvideo — тестовый ролик MP4 (H.264 + AAC) средствами macOS, для проверки декодера Runix.
// swiftc -O mkvideo.swift -o mkvideo;  ./mkvideo out.mp4 W H seconds baseline|main|high
import Foundation
import AVFoundation
import CoreGraphics

let a = CommandLine.arguments
let out = URL(fileURLWithPath: a[1])
let W = Int(a[2])!, H = Int(a[3])!, secs = Int(a[4])!
let prof = a.count > 5 ? a[5] : "baseline"
let fps = 30
try? FileManager.default.removeItem(at: out)
let wr = try! AVAssetWriter(outputURL: out, fileType: .mp4)
let level: String = prof == "high" ? AVVideoProfileLevelH264HighAutoLevel : prof == "main" ? AVVideoProfileLevelH264MainAutoLevel : AVVideoProfileLevelH264BaselineAutoLevel
let vin = AVAssetWriterInput(mediaType: .video, outputSettings: [
    AVVideoCodecKey: AVVideoCodecType.h264, AVVideoWidthKey: W, AVVideoHeightKey: H,
    AVVideoCompressionPropertiesKey: [AVVideoProfileLevelKey: level, AVVideoAverageBitRateKey: W * H * 3,
                                      AVVideoMaxKeyFrameIntervalKey: 45, AVVideoAllowFrameReorderingKey: prof != "baseline"]])
vin.expectsMediaDataInRealTime = false
let ad = AVAssetWriterInputPixelBufferAdaptor(assetWriterInput: vin, sourcePixelBufferAttributes: [
    kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA, kCVPixelBufferWidthKey as String: W, kCVPixelBufferHeightKey as String: H])
wr.add(vin)
let ain = AVAssetWriterInput(mediaType: .audio, outputSettings: [
    AVFormatIDKey: kAudioFormatMPEG4AAC, AVSampleRateKey: 44100, AVNumberOfChannelsKey: 2, AVEncoderBitRateKey: 128000])
ain.expectsMediaDataInRealTime = false
wr.add(ain)
wr.startWriting(); wr.startSession(atSourceTime: .zero)

// звук: два тона, меняющаяся частота
let rate = 44100.0, n = Int(rate) * secs
let fmt = AVAudioFormat(commonFormat: .pcmFormatFloat32, sampleRate: rate, channels: 2, interleaved: false)!
var pos = 0
func audioUpTo(_ lim: Int) {
while pos < min(lim, n) {
    while !ain.isReadyForMoreMediaData { usleep(1000) }
    let cnt = min(4096, min(lim, n) - pos)
    let buf = AVAudioPCMBuffer(pcmFormat: fmt, frameCapacity: AVAudioFrameCount(cnt))!
    buf.frameLength = AVAudioFrameCount(cnt)
    for i in 0..<cnt {
        let tt = Double(pos + i) / rate
        buf.floatChannelData![0][i] = Float(0.3 * sin(2 * .pi * (300 + 200 * tt) * tt))
        buf.floatChannelData![1][i] = Float(0.3 * sin(2 * .pi * 660 * tt) * (0.5 + 0.5 * sin(tt * 3)))
    }
    var asbd = fmt.streamDescription.pointee
    var desc: CMAudioFormatDescription?
    CMAudioFormatDescriptionCreate(allocator: nil, asbd: &asbd, layoutSize: 0, layout: nil, magicCookieSize: 0, magicCookie: nil, extensions: nil, formatDescriptionOut: &desc)
    var sb: CMSampleBuffer?
    CMAudioSampleBufferCreateWithPacketDescriptions(allocator: nil, dataBuffer: nil, dataReady: false, makeDataReadyCallback: nil, refcon: nil, formatDescription: desc!,
        sampleCount: cnt, presentationTimeStamp: CMTime(value: CMTimeValue(pos), timescale: 44100), packetDescriptions: nil, sampleBufferOut: &sb)
    CMSampleBufferSetDataBufferFromAudioBufferList(sb!, blockBufferAllocator: nil, blockBufferMemoryAllocator: nil, flags: 0, bufferList: buf.audioBufferList)
    ain.append(sb!)
    pos += cnt
}
}

// видео: градиент, движущиеся круги и квадраты, полоски, текст
for f in 0..<(secs * fps) {
    while !vin.isReadyForMoreMediaData { usleep(1000) }
    var pb: CVPixelBuffer?
    CVPixelBufferPoolCreatePixelBuffer(nil, ad.pixelBufferPool!, &pb)
    CVPixelBufferLockBaseAddress(pb!, [])
    let ctx = CGContext(data: CVPixelBufferGetBaseAddress(pb!), width: W, height: H, bitsPerComponent: 8, bytesPerRow: CVPixelBufferGetBytesPerRow(pb!),
                        space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.premultipliedFirst.rawValue | CGBitmapInfo.byteOrder32Little.rawValue)!
    let t = Double(f) / Double(fps)
    for y in stride(from: 0, to: H, by: 4) {
        ctx.setFillColor(red: 0.1 + 0.4 * Double(y) / Double(H), green: 0.2 + 0.2 * sin(t + Double(y) / 40), blue: 0.6, alpha: 1)
        ctx.fill(CGRect(x: 0, y: y, width: W, height: 4))
    }
    for i in 0..<6 {
        let x = Double(W) * (0.5 + 0.4 * sin(t * (0.7 + Double(i) * 0.3) + Double(i)))
        let y = Double(H) * (0.5 + 0.4 * cos(t * (0.9 + Double(i) * 0.2) + Double(i) * 2))
        ctx.setFillColor(red: Double(i % 3) / 2, green: Double((i + 1) % 3) / 2, blue: Double((i + 2) % 3) / 2, alpha: 1)
        if i % 2 == 0 { ctx.fillEllipse(in: CGRect(x: x - 30, y: y - 30, width: 60, height: 60)) }
        else { ctx.fill(CGRect(x: x - 25, y: y - 20, width: 50, height: 40)) }
    }
    for k in 0..<12 { ctx.setFillColor(gray: Double(k % 2), alpha: 1); ctx.fill(CGRect(x: (k * 9 + f * 2) % W, y: 10, width: 4, height: H / 5)) }
    CVPixelBufferUnlockBaseAddress(pb!, [])
    ad.append(pb!, withPresentationTime: CMTime(value: CMTimeValue(f), timescale: CMTimeScale(fps)))
    audioUpTo((f + 1) * 44100 / fps)
}
vin.markAsFinished()
audioUpTo(n)

ain.markAsFinished()
let sem = DispatchSemaphore(value: 0)
wr.finishWriting { sem.signal() }
sem.wait()
print(wr.status == .completed ? "ok \(out.path)" : "fail \(String(describing: wr.error))")
