import AppKit
import MetalKit
import ScreenCaptureKit
import CoreVideo
import CoreMedia

// Paylaşılan Metal nesneleri
final class Renderer {
    let device: MTLDevice
    let queue: MTLCommandQueue
    let pipeline: MTLRenderPipelineState
    let sampler: MTLSamplerState
    var textureCache: CVMetalTextureCache!

    init() throws {
        guard let device = MTLCreateSystemDefaultDevice(),
              let queue = device.makeCommandQueue() else {
            throw NSError(domain: "CRT", code: 1, userInfo: [NSLocalizedDescriptionKey: "Metal cihazı bulunamadı"])
        }
        self.device = device
        self.queue = queue

        let lib = try device.makeLibrary(source: crtShaderSource, options: nil)
        let desc = MTLRenderPipelineDescriptor()
        desc.vertexFunction = lib.makeFunction(name: "vmain")
        desc.fragmentFunction = lib.makeFunction(name: "fmain")
        desc.colorAttachments[0].pixelFormat = .bgra8Unorm
        pipeline = try device.makeRenderPipelineState(descriptor: desc)

        let sd = MTLSamplerDescriptor()
        sd.minFilter = .linear
        sd.magFilter = .linear
        sd.sAddressMode = .clampToEdge
        sd.tAddressMode = .clampToEdge
        sampler = device.makeSamplerState(descriptor: sd)!

        var cache: CVMetalTextureCache?
        CVMetalTextureCacheCreate(nil, nil, device, nil, &cache)
        textureCache = cache

        let td = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: .bgra8Unorm, width: 1, height: 1, mipmapped: false)
        emptyTexture = device.makeTexture(descriptor: td)!
        var zero: UInt32 = 0
        emptyTexture.replace(region: MTLRegionMake2D(0, 0, 1, 1), mipmapLevel: 0, withBytes: &zero, bytesPerRow: 4)
    }
    let emptyTexture: MTLTexture
}

// Yakalanan son kareyi thread-safe tutar
final class FrameBox {
    private let lock = NSLock()
    private var buffer: CVPixelBuffer?
    func set(_ b: CVPixelBuffer) { lock.lock(); buffer = b; lock.unlock() }
    func get() -> CVPixelBuffer? { lock.lock(); defer { lock.unlock() }; return buffer }
}

final class StreamOutput: NSObject, SCStreamOutput, SCStreamDelegate {
    let box: FrameBox
    var onStop: ((Error) -> Void)?
    var onFrame: (() -> Void)?
    init(box: FrameBox) { self.box = box }

    func stream(_ stream: SCStream, didOutputSampleBuffer sb: CMSampleBuffer, of type: SCStreamOutputType) {
        guard type == .screen, sb.isValid else { return }
        guard let atts = CMSampleBufferGetSampleAttachmentsArray(sb, createIfNecessary: false) as? [[SCStreamFrameInfo: Any]],
              let rawStatus = atts.first?[.status] as? Int,
              let status = SCFrameStatus(rawValue: rawStatus),
              status == .complete,
              let pb = sb.imageBuffer else { return }
        box.set(pb)
        onFrame?()
    }

    func stream(_ stream: SCStream, didStopWithError error: Error) {
        CRTLog.log("stream durdu: \(error.localizedDescription)")
        onStop?(error)
    }
}

// Ekran başına bir kaplama penceresi + yakalama akışı
final class CRTOverlay: NSObject, MTKViewDelegate {
    let screen: NSScreen
    let window: NSWindow
    let view: MTKView
    let renderer: Renderer
    private let box = FrameBox()
    private let output: StreamOutput
    private var stream: SCStream?
    private let startTime = CACurrentMediaTime()
    private let captureQueue = DispatchQueue(label: "crt.capture", qos: .userInteractive)
    let renderScale: CGFloat
    private var fpsCount = 0
    private var fpsStart = CACurrentMediaTime()
    private var inFlight = 0                       // GPU'da bekleyen kare sayısı
    private var lastPresent: CFTimeInterval = 0
    private var lastFrameArrival: CFTimeInterval = 0
    private var skipped = 0
    var onStreamStopped: (() -> Void)?
    var name: String { "ekran\(displayID)" }

    var displayID: CGDirectDisplayID {
        (screen.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber)?.uint32Value ?? 0
    }

    init(screen: NSScreen, renderer: Renderer) {
        self.screen = screen
        self.renderer = renderer
        self.output = StreamOutput(box: box)
        self.renderScale = min(CGFloat(CRTSettings.shared.params.renderScale), screen.backingScaleFactor)

        window = NSWindow(contentRect: screen.frame, styleMask: .borderless, backing: .buffered, defer: false)
        window.setFrame(screen.frame, display: false)
        window.level = NSWindow.Level(rawValue: Int(CGShieldingWindowLevel()))
        window.canHide = false
        window.isOpaque = false               // alttaki pencereler "occluded" sayılıp yavaşlamasın
        window.backgroundColor = .clear
        window.hasShadow = false
        window.ignoresMouseEvents = true      // tıklamalar alttaki uygulamalara geçer
        window.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary, .stationary, .ignoresCycle]
        window.isReleasedWhenClosed = false
        window.animationBehavior = .none

        view = MTKView(frame: NSRect(origin: .zero, size: screen.frame.size), device: renderer.device)
        view.colorPixelFormat = .bgra8Unorm
        view.framebufferOnly = true
        view.isPaused = true                  // MTKView'in kendi zamanlayıcısı yerine ekranın display link'i
        view.enableSetNeedsDisplay = false
        view.autoResizeDrawable = false
        view.drawableSize = CGSize(width: screen.frame.width * renderScale, height: screen.frame.height * renderScale)
        if let ml = view.layer as? CAMetalLayer {
            ml.displaySyncEnabled = false     // vsync beklemeden hemen göster → daha az gecikme
            ml.maximumDrawableCount = 3
            ml.contentsScale = renderScale    // 2x modda bu olmadan görüntü 2 kat büyüyordu
        }
        view.clearColor = MTLClearColor(red: 0, green: 0, blue: 0, alpha: 0)
        view.layer?.isOpaque = false
        if let cs = screen.colorSpace?.cgColorSpace {
            view.colorspace = cs
        }
        super.init()
        view.delegate = self
        window.contentView = view
        // Yeni kare gelir gelmez çiz (bir sonraki tick'i bekleme)
        output.onFrame = { [weak self] in
            DispatchQueue.main.async {
                let now = CACurrentMediaTime()
                self?.lastFrameArrival = now
                if let s = self, now < s.probeUntil { s.probeFrames.append(now) }
                self?.drawNow()
            }
        }
        output.onStop = { [weak self] _ in
            DispatchQueue.main.async { self?.onStreamStopped?() }
        }
    }

    private var displayLink: CADisplayLink?

    func show() {
        window.orderFrontRegardless()
        SkySpace.shared.add(window)       // masaüstü geçişlerinden etkilenmeyen özel katman
        // Ekrana bağlı display link: pencere geçici olarak "görünmez" sayılsa da durmaz,
        // .common modunda olduğu için masaüstü geçişi/kaydırma animasyonlarında da çalışır.
        let link = screen.displayLink(target: self, selector: #selector(tick))
        link.add(to: .main, forMode: .common)
        displayLink = link
    }

    private var lastDraw: CFTimeInterval = 0

    /// Isınma / Düşük Güç Modu'nda true: çizim ve yakalama 30 FPS
    static var reduced = false
    /// Tam 1/60 verilirse ekranın 60 Hz kareleri birkaç ms erken geldiğinde atlanıyor ve
    /// yakalama 30 FPS'e düşüyor. Bu yüzden sınırı biraz gevşek tutuyoruz (1/120 ≈ ekran hızında).
    static var captureInterval: CMTime { CMTime(value: 1, timescale: reduced ? 40 : 120) }

    /// Ekran sabitken gerektiği kadar çiz:
    /// - hareketli efekt (titreme, parazit, bant, kayma) açıksa 60 FPS (azaltılmış modda 30)
    /// - hepsi kapalıysa saniyede 1 (yeni kare, fare hareketi veya ayar değişimi zaten anında çizdirir)
    @objc private func tick() {
        let p = CRTSettings.shared.params
        let animated = p.flicker > 0.001 || p.noise > 0.001 || p.rollBand > 0.001 || p.jitter > 0.001
        let interval: CFTimeInterval = animated ? (Self.reduced ? 1.0 / 30 : 1.0 / 60) : 1.0
        if CACurrentMediaTime() - lastDraw >= interval - 0.004 { drawNow() }
    }

    /// Fare hareketi / ayar değişimi: hemen çiz (azaltılmış modda en fazla 30 FPS)
    func requestDraw() {
        let minGap: CFTimeInterval = Self.reduced ? 1.0 / 30 : 1.0 / 120
        if CACurrentMediaTime() - lastDraw >= minGap { drawNow() }
    }

    /// Yakalama hızını değiştir (yeniden başlatmadan)
    func applyCaptureRate() {
        guard let s = stream, let cfg = streamConfig else { return }
        cfg.minimumFrameInterval = Self.captureInterval
        s.updateConfiguration(cfg) { err in
            if let err { CRTLog.log("yakalama hızı değiştirilemedi: \(err.localizedDescription)") }
        }
    }
    private var streamConfig: SCStreamConfiguration?

    /// Masaüstü değişince / uygulama değişince hemen en öne getir ve çiz
    func bringToFront() {
        // Özel katmandayken öne çekmeye gerek yok (öne çekmek pencereyi normal masaüstüne geri alabilir)
        if !SkySpace.shared.available {
            window.setFrame(screen.frame, display: false)
            window.orderFrontRegardless()
        }
        drawNow()
    }

    /// Günlük için durum özeti
    func status() -> String {
        let now = CACurrentMediaTime()
        let vis = window.occlusionState.contains(.visible)
        return "\(name): aktifMasaüstünde=\(window.isOnActiveSpace) görünür=\(vis) " +
            "sonKare=\(Int((now - lastFrameArrival) * 1000))ms sonÇizim=\(Int((now - lastPresent) * 1000))ms " +
            "gpuKuyruk=\(inFlight) atlanan=\(skipped)"
    }

    var looksBroken: Bool {
        // Özel katmandayken pencere hiçbir normal masaüstünde değildir; bu beklenen durum
        (!SkySpace.shared.available && !window.isOnActiveSpace) || !window.occlusionState.contains(.visible) ||
            CACurrentMediaTime() - lastPresent > 2.0
    }

    func startCapture(content: SCShareableContent, excludedWindowIDs: Set<CGWindowID>) async throws {
        guard let display = content.displays.first(where: { $0.displayID == displayID }) else {
            throw NSError(domain: "CRT", code: 2, userInfo: [NSLocalizedDescriptionKey: "Ekran bulunamadı"])
        }
        let excluded = content.windows.filter { excludedWindowIDs.contains($0.windowID) }
        let filter = SCContentFilter(display: display, excludingWindows: excluded)

        let scale = renderScale
        let cfg = SCStreamConfiguration()
        cfg.width = Int(screen.frame.width * scale)
        cfg.height = Int(screen.frame.height * scale)
        cfg.pixelFormat = kCVPixelFormatType_32BGRA
        cfg.minimumFrameInterval = Self.captureInterval
        cfg.queueDepth = 8   // biz aynı anda 3-4 tampon tutuyoruz; küçük kuyrukta macOS kare atlıyor
        cfg.showsCursor = false   // gerçek imleç zaten en üstte çiziliyor
        if let name = screen.colorSpace?.cgColorSpace?.name {
            cfg.colorSpaceName = name
        }

        let s = SCStream(filter: filter, configuration: cfg, delegate: output)
        try s.addStreamOutput(output, type: .screen, sampleHandlerQueue: captureQueue)
        try await s.startCapture()
        stream = s
        streamConfig = cfg
    }

    func stop() {
        displayLink?.invalidate()
        displayLink = nil
        view.delegate = nil
        if let s = stream {
            stream = nil
            Task { try? await s.stopCapture() }
        }
        SkySpace.shared.remove(window)
        window.orderOut(nil)
        window.close()
    }

    // MARK: MTKViewDelegate
    func mtkView(_ view: MTKView, drawableSizeWillChange size: CGSize) {}

    func draw(in view: MTKView) { drawNow() }

    private let renderQueue = DispatchQueue(label: "crt.render", qos: .userInteractive)
    private var rendering = false
    // Geçiş ölçümü: başlatıldıktan sonraki 1 sn'de yakalanan/çizilen kareler ve en uzun boşluk
    private var probeUntil: CFTimeInterval = 0
    private var probeFrames: [CFTimeInterval] = []
    private var probePresents: [CFTimeInterval] = []
    func startProbe() {
        probeUntil = CACurrentMediaTime() + 1.0
        probeFrames = []; probePresents = []
        DispatchQueue.main.asyncAfter(deadline: .now() + 1.05) { [weak self] in self?.reportProbe() }
    }
    private func maxGap(_ ts: [CFTimeInterval]) -> Int {
        guard ts.count > 1 else { return -1 }
        return Int(zip(ts.dropFirst(), ts).map { $0 - $1 }.max()! * 1000)
    }
    private func reportProbe() {
        CRTLog.log("geçiş ölçümü \(name): yakalanan=\(probeFrames.count) (en uzun boşluk \(maxGap(probeFrames))ms) " +
                   "çizilen=\(probePresents.count) (en uzun boşluk \(maxGap(probePresents))ms)")
    }
    private var pendingDraw = false   // çizim sürerken gelen istek: bitince en güncel kareyi çiz

    /// Uniform'ları ana thread'de hazırla, asıl çizimi (drawable bekleme dahil) arka planda yap.
    /// macOS drawable vermekte gecikirse (geçişler, pencere geçici görünmez) ana thread donmaz.
    private func drawNow() {
        lastDraw = CACurrentMediaTime()
        guard !rendering, inFlight < 2 else { pendingDraw = true; skipped += 1; return }
        pendingDraw = false
        guard window.occlusionState.contains(.visible) else { return }   // ekran kapalı/kilitliyken çizme
        guard let pb = box.get(), let layer = view.layer as? CAMetalLayer else { return }

        let s = CRTSettings.shared
        let p = s.params
        let scale = Float(renderScale)
        let tint = s.tintRGB
        var u = Uniforms()
        u.resX = Float(view.drawableSize.width)
        u.resY = Float(view.drawableSize.height)
        u.time = Float(CACurrentMediaTime() - startTime)
        u.scale = scale
        u.curvature = Float(p.curvature)
        u.scanline = Float(p.scanline)
        u.mask = Float(p.mask)
        u.pixelSize = Float(p.pixelSize) * scale
        u.flicker = Float(p.flicker)
        u.flickerSpeed = Float(p.flickerSpeed)
        u.warp = p.warp ? 1 : 0
        u.vignette = Float(p.vignette)
        u.chroma = Float(p.chroma)
        u.bloom = Float(p.bloom)
        u.noise = Float(p.noise)
        u.brightness = Float(p.brightness)
        u.saturation = Float(p.saturation)
        u.rollBand = Float(p.rollBand)
        u.cornerRadius = Float(p.cornerRadius)
        u.mono = Float(p.mono)
        u.tintR = tint.0; u.tintG = tint.1; u.tintB = tint.2
        u.jitter = Float(p.jitter)

        // Yazılım imleci: içerik koordinatında, bükülmeyle birlikte çizilir
        let sc = SoftwareCursor.shared
        var curTex = renderer.emptyTexture
        if sc.active {
            sc.refresh(device: renderer.device)
            let m = NSEvent.mouseLocation
            let f = screen.frame
            if f.contains(m), let t = sc.texture {
                curTex = t
                let x = (m.x - f.minX) / f.width
                let y = (f.maxY - m.y) / f.height
                u.curOn = 1
                u.curX = Float(x - sc.hotSpot.x / f.width)
                u.curY = Float(y - sc.hotSpot.y / f.height)
                u.curW = Float(sc.size.width / f.width)
                u.curH = Float(sc.size.height / f.height)
            }
        }

        rendering = true
        let renderer = self.renderer
        let name = self.name
        renderQueue.async { [weak self] in
            var presented = false
            defer {
                DispatchQueue.main.async {
                    guard let self else { return }
                    self.rendering = false
                    if presented { self.didPresent(w: CVPixelBufferGetWidth(pb), h: CVPixelBufferGetHeight(pb)) }
                    if self.pendingDraw { self.drawNow() }
                }
            }
            let t0 = CACurrentMediaTime()
            guard let drawable = layer.nextDrawable() else {
                CRTLog.log("\(name): drawable alınamadı")
                return
            }
            let waited = CACurrentMediaTime() - t0
            if waited > 0.1 { CRTLog.log("\(name): drawable beklemesi \(Int(waited * 1000))ms (ana thread etkilenmedi)") }

            let w = CVPixelBufferGetWidth(pb), h = CVPixelBufferGetHeight(pb)
            var cvTex: CVMetalTexture?
            CVMetalTextureCacheCreateTextureFromImage(nil, renderer.textureCache, pb, nil, .bgra8Unorm, w, h, 0, &cvTex)
            guard let cvTex, let tex = CVMetalTextureGetTexture(cvTex) else { return }

            let rpd = MTLRenderPassDescriptor()
            rpd.colorAttachments[0].texture = drawable.texture
            rpd.colorAttachments[0].loadAction = .dontCare
            rpd.colorAttachments[0].storeAction = .store
            guard let cb = renderer.queue.makeCommandBuffer(),
                  let enc = cb.makeRenderCommandEncoder(descriptor: rpd) else { return }
            enc.setRenderPipelineState(renderer.pipeline)
            enc.setFragmentTexture(tex, index: 0)
            enc.setFragmentTexture(curTex, index: 1)
            enc.setFragmentSamplerState(renderer.sampler, index: 0)
            enc.setFragmentBytes(&u, length: MemoryLayout<Uniforms>.stride, index: 0)
            enc.drawPrimitives(type: .triangleStrip, vertexStart: 0, vertexCount: 4)
            enc.endEncoding()
            cb.present(drawable)
            DispatchQueue.main.async { self?.inFlight += 1 }
            cb.addCompletedHandler { _ in
                _ = cvTex; _ = pb                       // GPU bitene kadar tamponları canlı tut
                DispatchQueue.main.async {
                    guard let self else { return }
                    self.inFlight -= 1
                    if self.pendingDraw && !self.rendering { self.drawNow() }
                }
            }
            cb.commit()
            presented = true
        }
    }

    private func didPresent(w: Int, h: Int) {
        lastPresent = CACurrentMediaTime()
        if lastPresent < probeUntil { probePresents.append(lastPresent) }
        fpsCount += 1
        let now = CACurrentMediaTime()
        if now - fpsStart >= 10 {
            CRTLog.log(String(format: "\(name): fps=%.1f boyut=%dx%d atlanan=%d", Double(fpsCount) / (now - fpsStart), w, h, skipped))
            fpsCount = 0; fpsStart = now
        }
    }
}
