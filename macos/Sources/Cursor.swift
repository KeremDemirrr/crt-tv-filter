import AppKit
import MetalKit

// MARK: - Basit dosya günlüğü (~/Library/Logs/CRT.log)
enum CRTLog {
    private static let queue = DispatchQueue(label: "crt.log")
    static let url: URL = {
        let dir = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Library/Logs")
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        return dir.appendingPathComponent("CRT.log")
    }()
    private static let fmt: DateFormatter = {
        let f = DateFormatter(); f.dateFormat = "HH:mm:ss.SSS"; return f
    }()

    static func reset() {
        queue.async { try? Data().write(to: url) }
    }

    static func log(_ s: String) {
        let line = "\(fmt.string(from: Date())) \(s)\n"
        queue.async {
            if let h = try? FileHandle(forWritingTo: url) {
                h.seekToEndOfFile(); h.write(line.data(using: .utf8)!); try? h.close()
            } else {
                try? line.data(using: .utf8)!.write(to: url)
            }
        }
    }
}

// MARK: - Yazılım imleci
// Görüntü bükülünce gerçek imleç ile gördüğün içerik ayrışır. Çözüm: gerçek imleci gizle,
// imleci içerikle aynı bükülmeden geçirerek kendimiz çiz. Böylece ekranda düğmenin üstünde
// görünen imleç, gerçekte de o düğmenin üstündedir.
final class SoftwareCursor {
    static let shared = SoftwareCursor()

    private(set) var hidden = false
    private(set) var texture: MTLTexture?
    private(set) var size = CGSize(width: 16, height: 16)   // point
    private(set) var hotSpot = CGPoint.zero                   // point, sol-üst köşeden
    private var lastImage: NSImage?
    private var lastRefresh: CFTimeInterval = 0
    private var loader: MTKTextureLoader?

    /// Gerçek imleç gizliyken mi çizmeliyiz
    var active: Bool { hidden }

    private var hideCount = 0                 // CGDisplayHideCursor sayaç tutar; kapatırken aynı sayıda göster
    private var monitors: [Any] = []
    private var activationObserver: NSObjectProtocol?
    private var lastReassert: CFTimeInterval = 0
    private var reshowCount = 0
    /// Fare hareket edince çağrılır (kaplamaları yeniden çizdirmek için)
    var onMouseMove: (() -> Void)?

    func setHidden(_ hide: Bool) {
        guard hide != hidden else { return }
        hidden = hide
        if hide {
            Self.allowBackgroundCursorHide()
            hideOnce()
            // macOS gerçek imleci zaman zaman geri getiriyor (başka uygulama öne gelince, imleç şekli
            // değişince). Fare her hareket ettiğinde kontrol et, görünürse tekrar gizle.
            let mask: NSEvent.EventTypeMask = [.mouseMoved, .leftMouseDragged, .rightMouseDragged,
                                               .otherMouseDragged, .leftMouseDown, .rightMouseDown]
            if let g = NSEvent.addGlobalMonitorForEvents(matching: mask, handler: { [weak self] _ in self?.mouseMoved() }) {
                monitors.append(g)
            }
            if let l = NSEvent.addLocalMonitorForEvents(matching: mask, handler: { [weak self] e in self?.mouseMoved(); return e }) {
                monitors.append(l)
            }
            activationObserver = NSWorkspace.shared.notificationCenter.addObserver(
                forName: NSWorkspace.didActivateApplicationNotification, object: nil, queue: .main) { [weak self] _ in
                self?.reassert(force: true)
                DispatchQueue.main.asyncAfter(deadline: .now() + 0.2) { self?.reassert(force: true) }
            }
        } else {
            monitors.forEach { NSEvent.removeMonitor($0) }
            monitors.removeAll()
            if let o = activationObserver { NSWorkspace.shared.notificationCenter.removeObserver(o) }
            activationObserver = nil
            for _ in 0..<max(hideCount, 1) { CGDisplayShowCursor(CGMainDisplayID()) }
            hideCount = 0
        }
        CRTLog.log("cursor hidden=\(hide) sistemGörünür=\(Self.systemCursorVisible())")
    }

    private func hideOnce() {
        CGDisplayHideCursor(CGMainDisplayID())
        hideCount += 1
    }

    private func mouseMoved() {
        reassert(force: false)
        onMouseMove?()
    }

    /// Gerçek imleç görünür olmuşsa tekrar gizle
    private func reassert(force: Bool) {
        guard hidden else { return }
        let now = CACurrentMediaTime()
        // Süreç içi görünürlük sorgusu güvenilir değil (sistem gizli derken "görünür" diyor),
        // o yüzden sorgulamadan gizliyoruz: uygulama değişiminde hemen, fare hareketinde saniyede en fazla 1
        if !force && now - lastReassert < 1.0 { return }
        lastReassert = now
        do {
            Self.allowBackgroundCursorHide()
            hideOnce()
            reshowCount += 1
            if reshowCount <= 20 || reshowCount % 100 == 0 {
                CRTLog.log("imleç tekrar gizlendi (#\(reshowCount))")
            }
        }
    }

    /// CGCursorIsVisible Swift'te kapalı; sembolü doğrudan çağırıyoruz
    static func systemCursorVisible() -> Bool {
        typealias Fn = @convention(c) () -> Int32
        guard let f = dlsym(UnsafeMutableRawPointer(bitPattern: -2), "CGCursorIsVisible") else { return false }
        return unsafeBitCast(f, to: Fn.self)() != 0
    }

    /// Arka plandaki bir uygulamanın imleci gizleyebilmesi için gereken WindowServer ayarı
    private static func allowBackgroundCursorHide() {
        typealias DefConn = @convention(c) () -> Int32
        typealias SetProp = @convention(c) (Int32, Int32, CFString, CFTypeRef) -> Int32
        let rtldDefault = UnsafeMutableRawPointer(bitPattern: -2)
        guard let a = dlsym(rtldDefault, "_CGSDefaultConnection"),
              let b = dlsym(rtldDefault, "CGSSetConnectionProperty") else {
            CRTLog.log("cursor: CGS fonksiyonları bulunamadı")
            return
        }
        let conn = unsafeBitCast(a, to: DefConn.self)()
        let r = unsafeBitCast(b, to: SetProp.self)(conn, conn, "SetsCursorInBackground" as CFString, kCFBooleanTrue)
        CRTLog.log("cursor: SetsCursorInBackground -> \(r)")
    }

    /// İmleç şeklini (ok, el, I-beam...) ara sıra güncelle
    func refresh(device: MTLDevice) {
        let now = CACurrentMediaTime()
        guard now - lastRefresh > 0.05 else { return }
        lastRefresh = now
        let cur = NSCursor.currentSystem ?? NSCursor.arrow
        let img = cur.image
        if img === lastImage, texture != nil { return }
        lastImage = img
        if loader == nil { loader = MTKTextureLoader(device: device) }
        var rect = CGRect(origin: .zero, size: img.size)
        guard let cg = img.cgImage(forProposedRect: &rect, context: nil, hints: nil),
              let tex = try? loader?.newTexture(cgImage: cg, options: [.SRGB: false]) else { return }
        texture = tex
        size = img.size
        hotSpot = cur.hotSpot
    }
}
