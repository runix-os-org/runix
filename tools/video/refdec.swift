// refdec — эталон: декодирует MP4 средствами macOS в сырые кадры I420 (out.yuv) и звук s16 стерео (out.pcm).
// Декодер H.264 обязан совпасть с эталоном бит в бит.
import Foundation
import AVFoundation
let a = CommandLine.arguments
let asset = AVAsset(url: URL(fileURLWithPath: a[1]))
let rd = try! AVAssetReader(asset: asset)
let vt = asset.tracks(withMediaType: .video)[0]
let vo = AVAssetReaderTrackOutput(track: vt, outputSettings: [kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_420YpCbCr8Planar])
rd.add(vo)
var ao: AVAssetReaderTrackOutput? = nil
if let at = asset.tracks(withMediaType: .audio).first {
    ao = AVAssetReaderTrackOutput(track: at, outputSettings: [AVFormatIDKey: kAudioFormatLinearPCM, AVLinearPCMBitDepthKey: 16, AVLinearPCMIsFloatKey: false, AVLinearPCMIsBigEndianKey: false, AVLinearPCMIsNonInterleaved: false])
    rd.add(ao!)
}
rd.startReading()
FileManager.default.createFile(atPath: a[2], contents: nil)
let fy = FileHandle(forWritingAtPath: a[2])!
var nf = 0
while let sb = vo.copyNextSampleBuffer() {
    guard let pb = CMSampleBufferGetImageBuffer(sb) else { continue }
    CVPixelBufferLockBaseAddress(pb, .readOnly)
    for p in 0..<3 {
        let base = CVPixelBufferGetBaseAddressOfPlane(pb, p)!, bpr = CVPixelBufferGetBytesPerRowOfPlane(pb, p)
        let w = CVPixelBufferGetWidthOfPlane(pb, p), h = CVPixelBufferGetHeightOfPlane(pb, p)
        for y in 0..<h { fy.write(Data(bytes: base + y * bpr, count: w)) }
    }
    CVPixelBufferUnlockBaseAddress(pb, .readOnly)
    nf += 1
}
fy.closeFile()
var ns = 0
if let ao = ao, a.count > 3 {
    FileManager.default.createFile(atPath: a[3], contents: nil)
    let fa = FileHandle(forWritingAtPath: a[3])!
    while let sb = ao.copyNextSampleBuffer() {
        if let bb = CMSampleBufferGetDataBuffer(sb) {
            var len = 0; var ptr: UnsafeMutablePointer<CChar>?
            CMBlockBufferGetDataPointer(bb, atOffset: 0, lengthAtOffsetOut: nil, totalLengthOut: &len, dataPointerOut: &ptr)
            fa.write(Data(bytes: ptr!, count: len)); ns += len / 4
        }
    }
    fa.closeFile()
}
print("frames \(nf) \(vt.naturalSize) audio samples \(ns)")
