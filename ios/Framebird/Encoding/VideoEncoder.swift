import CoreMedia
import Foundation
import VideoToolbox

/// One encoded H.264 access unit, already in the wire layout.
struct EncodedFrame {
    let avcc: Data          // NAL units with 4-byte big-endian lengths
    let ptsMicros: UInt64
    let isKeyframe: Bool
    let sps: Data?          // present on keyframes
    let pps: Data?
}

/// Real-time hardware H.264 encoding with VideoToolbox, tuned for low latency. Frames larger
/// than the mode (1440p captured from a 4K format) are scaled down in hardware first.
final class VideoEncoder {
    var onEncoded: ((EncodedFrame) -> Void)?

    private var session: VTCompressionSession?
    private var scaler: VTPixelTransferSession?
    private var scaledPool: CVPixelBufferPool?
    private var forceKeyframe = true
    private(set) var mode: VideoMode?

    deinit {
        invalidate()
    }

    func configure(mode: VideoMode) throws {
        invalidate()

        var session: VTCompressionSession?
        let spec: [CFString: Any] = [kVTVideoEncoderSpecification_EnableLowLatencyRateControl: true]
        let status = VTCompressionSessionCreate(
            allocator: nil, width: mode.width, height: mode.height, codecType: kCMVideoCodecType_H264,
            encoderSpecification: spec as CFDictionary, imageBufferAttributes: nil, compressedDataAllocator: nil,
            outputCallback: nil, refcon: nil, compressionSessionOut: &session)
        guard status == noErr, let session else { throw NSError(domain: NSOSStatusErrorDomain, code: Int(status)) }

        let properties: [CFString: Any] = [
            kVTCompressionPropertyKey_RealTime: true,
            kVTCompressionPropertyKey_ProfileLevel: kVTProfileLevel_H264_High_AutoLevel,
            kVTCompressionPropertyKey_AllowFrameReordering: false,
            kVTCompressionPropertyKey_AverageBitRate: mode.bitrate,
            kVTCompressionPropertyKey_ExpectedFrameRate: mode.fps,
            kVTCompressionPropertyKey_MaxKeyFrameInterval: mode.fps * 2,
            kVTCompressionPropertyKey_MaxKeyFrameIntervalDuration: 2,
        ]
        VTSessionSetProperties(session, propertyDictionary: properties as CFDictionary)
        VTCompressionSessionPrepareToEncodeFrames(session)

        self.session = session
        self.mode = mode
        forceKeyframe = true
    }

    /// `pixelBuffer` at the mode's size: as is when it already matches, else scaled into a pooled buffer.
    private func sized(_ pixelBuffer: CVPixelBuffer, for mode: VideoMode) -> CVPixelBuffer? {
        if CVPixelBufferGetWidth(pixelBuffer) == Int(mode.width) && CVPixelBufferGetHeight(pixelBuffer) == Int(mode.height) {
            return pixelBuffer
        }
        if scaler == nil {
            var transfer: VTPixelTransferSession?
            VTPixelTransferSessionCreate(allocator: nil, pixelTransferSessionOut: &transfer)
            scaler = transfer
        }
        if scaledPool == nil {
            let attributes: [CFString: Any] = [
                kCVPixelBufferPixelFormatTypeKey: CVPixelBufferGetPixelFormatType(pixelBuffer),
                kCVPixelBufferWidthKey: Int(mode.width),
                kCVPixelBufferHeightKey: Int(mode.height),
                kCVPixelBufferIOSurfacePropertiesKey: [:] as CFDictionary,
            ]
            CVPixelBufferPoolCreate(nil, nil, attributes as CFDictionary, &scaledPool)
        }
        guard let scaler, let scaledPool else { return nil }
        var output: CVPixelBuffer?
        guard CVPixelBufferPoolCreatePixelBuffer(nil, scaledPool, &output) == kCVReturnSuccess, let output,
              VTPixelTransferSessionTransferImage(scaler, from: pixelBuffer, to: output) == noErr else { return nil }
        return output
    }

    func requestKeyframe() {
        forceKeyframe = true
    }

    func encode(_ pixelBuffer: CVPixelBuffer, presentationTime: CMTime) {
        guard let session, let mode, let pixelBuffer = sized(pixelBuffer, for: mode) else { return }
        var frameProperties: CFDictionary?
        if forceKeyframe {
            frameProperties = [kVTEncodeFrameOptionKey_ForceKeyFrame: true] as CFDictionary
            forceKeyframe = false
        }
        VTCompressionSessionEncodeFrame(
            session, imageBuffer: pixelBuffer, presentationTimeStamp: presentationTime, duration: .invalid,
            frameProperties: frameProperties, infoFlagsOut: nil
        ) { [weak self] status, _, sampleBuffer in
            guard status == noErr, let sampleBuffer, let self else { return }
            if let frame = Self.package(sampleBuffer) {
                self.onEncoded?(frame)
            }
        }
    }

    func invalidate() {
        if let session {
            VTCompressionSessionCompleteFrames(session, untilPresentationTimeStamp: .invalid)
            VTCompressionSessionInvalidate(session)
        }
        session = nil
        mode = nil
        scaledPool = nil // sized for the old mode
    }

    // MARK: - Packaging

    private static func package(_ sampleBuffer: CMSampleBuffer) -> EncodedFrame? {
        guard let block = CMSampleBufferGetDataBuffer(sampleBuffer) else { return nil }

        var length = 0
        var pointer: UnsafeMutablePointer<CChar>?
        guard CMBlockBufferGetDataPointer(block, atOffset: 0, lengthAtOffsetOut: nil, totalLengthOut: &length,
                                          dataPointerOut: &pointer) == noErr, let pointer else { return nil }
        let avcc = Data(bytes: pointer, count: length)

        let keyframe = !isNotSync(sampleBuffer)
        var sps: Data?
        var pps: Data?
        if keyframe, let format = CMSampleBufferGetFormatDescription(sampleBuffer) {
            sps = parameterSet(format, index: 0)
            pps = parameterSet(format, index: 1)
        }

        let pts = CMSampleBufferGetPresentationTimeStamp(sampleBuffer)
        let micros = UInt64(max(0, CMTimeGetSeconds(pts)) * 1_000_000)
        return EncodedFrame(avcc: avcc, ptsMicros: micros, isKeyframe: keyframe, sps: sps, pps: pps)
    }

    private static func isNotSync(_ sampleBuffer: CMSampleBuffer) -> Bool {
        guard let attachments = CMSampleBufferGetSampleAttachmentsArray(sampleBuffer, createIfNecessary: false)
                as? [[CFString: Any]], let first = attachments.first else { return false }
        return first[kCMSampleAttachmentKey_NotSync] as? Bool ?? false
    }

    private static func parameterSet(_ format: CMFormatDescription, index: Int) -> Data? {
        var pointer: UnsafePointer<UInt8>?
        var size = 0
        let status = CMVideoFormatDescriptionGetH264ParameterSetAtIndex(
            format, parameterSetIndex: index, parameterSetPointerOut: &pointer, parameterSetSizeOut: &size,
            parameterSetCountOut: nil, nalUnitHeaderLengthOut: nil)
        guard status == noErr, let pointer else { return nil }
        return Data(bytes: pointer, count: size)
    }
}
