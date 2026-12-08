import AppKit
import SwiftUI
import ScreenCaptureKit
import Carbon.HIToolbox
import Combine

final class AppDelegate: NSObject, NSApplicationDelegate {
    static weak var shared: AppDelegate?

    private var statusItem: NSStatusItem!
    private var toggleItem: NSMenuItem!
    private var overlays: [CRTOverlay] = []
    private var renderer: Renderer?
    private var settingsWindow: NSWindow?
    private var hotKeyRef: EventHotKeyRef?
    private var enabled = false
    private var starting = false
    private var rebuildWork: DispatchWorkItem?
    private var scaleSub: AnyCancellable?
    private var warpSub: AnyCancellable?
    private var paramsSub: AnyCancellable?
    private var fpsSub: AnyCancellable?
    private var watchdog: Timer?
    private var lastWatchdogLog: CFTimeInterval = 0

    func applicationDidFinishLaunching(_ note: Notification) {
        AppDelegate.shared = self
        CRTLog.reset()
        CRTLog.log("CRT başladı, ekranlar=\(NSScreen.screens.count)")
        do { renderer = try Renderer() } catch {
            alert("Metal başlatılamadı", error.localizedDescription)
            NSApp.terminate(nil)
            return
        }
        setupMenu()
        registerHotKey()
        // Masaüstü (Space) değişince, tam ekran uygulamaya girince veya uygulama değişince kaplamayı hemen öne al
        let wsnc = NSWorkspace.shared.notificationCenter
        for name in [NSWorkspace.activeSpaceDidChangeNotification, NSWorkspace.didActivateApplicationNotification] {
            wsnc.addObserver(self, selector: #selector(refront(_:)), name: name, object: nil)
        }
        // Kalite değişince kaplamaları yeniden kur
        scaleSub = CRTSettings.shared.$params.map(\.renderScale).removeDuplicates().dropFirst()
            .sink { [weak self] _ in self?.screensChanged() }
        warpSub = CRTSettings.shared.$params.map(\.warp).removeDuplicates().dropFirst()
            .sink { [weak self] _ in DispatchQueue.main.async { self?.updateCursor() } }

        // Ayar değişince sabit ekranda da hemen yeniden çiz
        paramsSub = CRTSettings.shared.$params.dropFirst().sink { [weak self] _ in
            DispatchQueue.main.async { self?.overlays.forEach { $0.requestDraw() } }
        }
        // Yazılım imleci hareket edince çiz
        SoftwareCursor.shared.onMouseMove = { [weak self] in
            DispatchQueue.main.async { self?.overlays.forEach { $0.requestDraw() } }
        }
        // 30 FPS modu: sadece ayarlardaki anahtarla değişir (otomatik değil)
        fpsSub = CRTSettings.shared.$params.map(\.fps30).removeDuplicates()
            .sink { [weak self] _ in self?.updatePerformanceMode() }

        // Bekçi: kaplama masaüstünde değilse / görünmüyorsa / çizim durduysa düzelt ve günlüğe yaz
        watchdog = Timer.scheduledTimer(withTimeInterval: 0.25, repeats: true) { [weak self] _ in
            self?.checkOverlays()
        }
        RunLoop.main.add(watchdog!, forMode: .common)

        NotificationCenter.default.addObserver(self, selector: #selector(screensChanged),
                                               name: NSApplication.didChangeScreenParametersNotification, object: nil)

        if !CGPreflightScreenCaptureAccess() {
            CGRequestScreenCaptureAccess()
            alert("Ekran Kaydı izni gerekli",
                  "Sistem Ayarları › Gizlilik ve Güvenlik › Ekran ve Sistem Sesi Kaydı bölümünden CRT'ye izin ver, sonra uygulamayı yeniden aç.")
            return
        }
        setEnabled(true)
    }

    // MARK: Menü
    private func setupMenu() {
        statusItem = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
        statusItem.button?.image = NSImage(systemSymbolName: "tv", accessibilityDescription: "CRT")

        let menu = NSMenu()
        toggleItem = NSMenuItem(title: "CRT Filtresi", action: #selector(toggle), keyEquivalent: "c")
        toggleItem.keyEquivalentModifierMask = [.control, .option, .command]
        toggleItem.target = self
        menu.addItem(toggleItem)
        menu.addItem(.separator())

        let presets = NSMenuItem(title: "Hazır Ayarlar", action: nil, keyEquivalent: "")
        let sub = NSMenu()
        for (i, p) in Preset.allCases.enumerated() {
            let it = NSMenuItem(title: p.rawValue, action: #selector(applyPreset(_:)), keyEquivalent: "")
            it.tag = i
            it.target = self
            sub.addItem(it)
        }
        presets.submenu = sub
        menu.addItem(presets)

        let settings = NSMenuItem(title: "Ayarlar…", action: #selector(showSettings), keyEquivalent: ",")
        settings.target = self
        menu.addItem(settings)
        menu.addItem(.separator())
        let quit = NSMenuItem(title: "Çıkış", action: #selector(quit), keyEquivalent: "q")
        quit.target = self
        menu.addItem(quit)
        statusItem.menu = menu
        updateMenuState()
    }

    private func updateMenuState() {
        toggleItem.state = enabled ? .on : .off
        statusItem.button?.image = NSImage(systemSymbolName: enabled ? "tv.fill" : "tv",
                                           accessibilityDescription: "CRT")
    }

    @objc func toggle() { setEnabled(!enabled) }

    @objc private func applyPreset(_ sender: NSMenuItem) {
        CRTSettings.shared.apply(Preset.allCases[sender.tag])
        if !enabled { setEnabled(true) }
    }

    @objc private func showSettings() {
        if settingsWindow == nil {
            let w = NSWindow(contentViewController: NSHostingController(rootView: SettingsView()))
            w.title = "CRT Ayarları"
            w.styleMask = [.titled, .closable, .miniaturizable]
            w.isReleasedWhenClosed = false
            w.center()
            settingsWindow = w
        }
        NSApp.activate(ignoringOtherApps: true)
        settingsWindow?.makeKeyAndOrderFront(nil)
    }

    @objc private func quit() {
        teardown()
        NSApp.terminate(nil)
    }

    // MARK: Aç / Kapat
    private func setEnabled(_ on: Bool) {
        if on {
            guard !enabled, !starting else { return }
            starting = true
            Task { @MainActor in
                do {
                    try await self.buildOverlays()
                    self.enabled = true
                    CRTLog.log("filtre açıldı")
                } catch {
                    self.teardown()
                    self.alert("CRT başlatılamadı", error.localizedDescription)
                }
                self.starting = false
                self.updateMenuState()
                self.updateCursor()
            }
        } else {
            teardown()
            enabled = false
            updateMenuState()
            updateCursor()
            CRTLog.log("filtre kapatıldı")
        }
    }

    /// Görüntü bükülüyorsa gerçek imleci gizle, imleci filtre içinde biz çizeriz
    private func updateCursor() {
        SoftwareCursor.shared.setHidden(enabled && CRTSettings.shared.params.warp)
    }

    private func updatePerformanceMode() {
        DispatchQueue.main.async {
            let reduced = CRTSettings.shared.params.fps30
            CRTLog.log("performans: \(reduced ? "30 FPS" : "60 FPS") (ayardan)")
            guard reduced != CRTOverlay.reduced else { return }
            CRTOverlay.reduced = reduced
            self.overlays.forEach { $0.applyCaptureRate() }
        }
    }

    private func checkOverlays() {
        guard enabled else { return }
        for o in overlays where o.looksBroken {
            let now = CACurrentMediaTime()
            if now - lastWatchdogLog > 1 {
                CRTLog.log("bekçi: \(o.status())")
                lastWatchdogLog = now
            }
            o.bringToFront()
        }
    }

    func applicationWillTerminate(_ notification: Notification) {
        SoftwareCursor.shared.setHidden(false)
        teardown()
        SkySpace.shared.destroy()
    }

    @MainActor
    private func buildOverlays() async throws {
        guard let renderer else { return }
        teardown()
        let newOverlays = NSScreen.screens.map { CRTOverlay(screen: $0, renderer: renderer) }
        for o in newOverlays {
            o.onStreamStopped = { [weak self] in
                CRTLog.log("yakalama durdu, yeniden başlatılıyor")
                self?.screensChanged()
            }
        }
        newOverlays.forEach { $0.show() }
        overlays = newOverlays

        // Pencereler ekranda olduktan sonra paylaşılabilir içeriği al, sadece kaplama pencerelerini hariç tut
        let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: false)
        let ids = Set(newOverlays.map { CGWindowID($0.window.windowNumber) })
        for o in newOverlays {
            try await o.startCapture(content: content, excludedWindowIDs: ids)
        }
    }

    private func teardown() {
        overlays.forEach { $0.stop() }
        overlays.removeAll()
    }

    @objc private func refront(_ note: Notification) {
        let kind = note.name == NSWorkspace.activeSpaceDidChangeNotification ? "masaüstü değişti" : "uygulama değişti"
        let app = (note.userInfo?[NSWorkspace.applicationUserInfoKey] as? NSRunningApplication)?.localizedName ?? ""
        CRTLog.log("\(kind) \(app) | " + overlays.map { $0.status() }.joined(separator: " | "))
        overlays.forEach { $0.bringToFront(); $0.startProbe() }
        // Geçiş animasyonu bitince bir kez daha (macOS pencereyi animasyon sonunda yeniden dizebiliyor)
        for delay in [0.25, 0.8] {
            DispatchQueue.main.asyncAfter(deadline: .now() + delay) { [weak self] in
                guard let self else { return }
                CRTLog.log("  +\(delay)s " + self.overlays.map { $0.status() }.joined(separator: " | "))
                self.overlays.forEach { $0.bringToFront() }
            }
        }
    }

    @objc private func screensChanged() {
        guard enabled else { return }
        rebuildWork?.cancel()
        let work = DispatchWorkItem { [weak self] in
            guard let self, self.enabled else { return }
            self.enabled = false
            self.setEnabled(true)
        }
        rebuildWork = work
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.8, execute: work)
    }

    // MARK: Global kısayol ⌃⌥⌘C
    private func registerHotKey() {
        var spec = EventTypeSpec(eventClass: OSType(kEventClassKeyboard), eventKind: UInt32(kEventHotKeyPressed))
        InstallEventHandler(GetApplicationEventTarget(), { _, _, _ in
            DispatchQueue.main.async { AppDelegate.shared?.toggle() }
            return noErr
        }, 1, &spec, nil, nil)
        let id = EventHotKeyID(signature: OSType(0x43525446), id: 1)
        RegisterEventHotKey(UInt32(kVK_ANSI_C), UInt32(cmdKey | optionKey | controlKey), id,
                            GetApplicationEventTarget(), 0, &hotKeyRef)
    }

    private func alert(_ title: String, _ text: String) {
        NSApp.activate(ignoringOtherApps: true)
        let a = NSAlert()
        a.messageText = title
        a.informativeText = text
        a.runModal()
    }
}

let app = NSApplication.shared
let delegate = AppDelegate()
app.delegate = delegate
app.setActivationPolicy(.accessory)
app.run()
