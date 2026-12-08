import AppKit

/// Kaplama pencerelerini macOS'un tüm masaüstlerinin (Space) üstünde duran özel bir katmana koyar.
///
/// Normal "tüm masaüstlerinde görün" pencereleri, masaüstü / tam ekran uygulama geçişinde
/// animasyon bitene kadar yeni masaüstüne taşınmıyor; bu sırada filtre kayboluyor ya da geç geliyor.
/// Kendi Space'imizi oluşturup ona yüksek bir seviye verince pencere hiçbir geçişten etkilenmez
/// (kilit ekranı ve bildirimler de böyle çalışır). SkyLight özel bir framework olduğundan
/// fonksiyonlar çalışma anında aranır; bulunamazsa normal davranışa geri dönülür.
final class SkySpace {
    static let shared = SkySpace()

    private typealias MainConn = @convention(c) () -> Int32
    private typealias SpaceCreate = @convention(c) (Int32, Int32, CFDictionary?) -> UInt64
    private typealias SetLevel = @convention(c) (Int32, UInt64, Int32) -> Int32
    private typealias WinsSpaces = @convention(c) (Int32, CFArray, CFArray) -> Void
    private typealias Spaces = @convention(c) (Int32, CFArray) -> Void
    private typealias Destroy = @convention(c) (Int32, UInt64) -> Void

    private var cid: Int32 = 0
    private var space: UInt64 = 0
    private var addFn: WinsSpaces?
    private var removeFn: WinsSpaces?
    private var hideFn: Spaces?
    private var destroyFn: Destroy?
    private(set) var available = false

    private init() {
        guard let h = dlopen("/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight", RTLD_NOW),
              let mc = dlsym(h, "SLSMainConnectionID"),
              let sc = dlsym(h, "SLSSpaceCreate"),
              let sl = dlsym(h, "SLSSpaceSetAbsoluteLevel"),
              let aw = dlsym(h, "SLSAddWindowsToSpaces"),
              let rw = dlsym(h, "SLSRemoveWindowsFromSpaces"),
              let ss = dlsym(h, "SLSShowSpaces"),
              let hs = dlsym(h, "SLSHideSpaces"),
              let sd = dlsym(h, "SLSSpaceDestroy") else {
            CRTLog.log("skyspace: SkyLight fonksiyonları bulunamadı, normal pencere kullanılacak")
            return
        }
        cid = unsafeBitCast(mc, to: MainConn.self)()
        space = unsafeBitCast(sc, to: SpaceCreate.self)(cid, 1, nil)
        guard space != 0 else {
            CRTLog.log("skyspace: Space oluşturulamadı")
            return
        }
        let r = unsafeBitCast(sl, to: SetLevel.self)(cid, space, 100)
        unsafeBitCast(ss, to: Spaces.self)(cid, [NSNumber(value: space)] as CFArray)
        addFn = unsafeBitCast(aw, to: WinsSpaces.self)
        removeFn = unsafeBitCast(rw, to: WinsSpaces.self)
        hideFn = unsafeBitCast(hs, to: Spaces.self)
        destroyFn = unsafeBitCast(sd, to: Destroy.self)
        available = true
        CRTLog.log("skyspace: oluşturuldu id=\(space) seviye→\(r)")
    }

    func add(_ window: NSWindow) {
        guard available, let addFn else { return }
        addFn(cid, [NSNumber(value: window.windowNumber)] as CFArray, [NSNumber(value: space)] as CFArray)
        CRTLog.log("skyspace: pencere \(window.windowNumber) eklendi")
    }

    func remove(_ window: NSWindow) {
        guard available, let removeFn else { return }
        removeFn(cid, [NSNumber(value: window.windowNumber)] as CFArray, [NSNumber(value: space)] as CFArray)
    }

    func destroy() {
        guard available else { return }
        hideFn?(cid, [NSNumber(value: space)] as CFArray)
        destroyFn?(cid, space)
        available = false
    }
}
