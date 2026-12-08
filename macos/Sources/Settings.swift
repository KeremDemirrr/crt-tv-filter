import Foundation
import Combine

struct CRTParams: Codable, Equatable {
    var curvature: Double = 0.35
    var scanline: Double = 0.45
    var mask: Double = 0.30
    var pixelSize: Double = 1.0
    var flicker: Double = 0.30
    var vignette: Double = 0.45
    var chroma: Double = 0.30
    var bloom: Double = 0.30
    var noise: Double = 0.15
    var brightness: Double = 1.10
    var saturation: Double = 1.05
    var rollBand: Double = 0.25
    var cornerRadius: Double = 0.45
    var mono: Double = 0.0
    var tint: Int = 0          // 0 yeşil, 1 kehribar, 2 beyaz
    var jitter: Double = 0.0
    var renderScale: Double = 1.0   // 1 = hızlı, 2 = Retina
    var flickerSpeed: Double = 12   // Hz
    var warp: Bool = true           // görüntüyü gerçekten bük (imleç de bükülerek çizilir)
    var fps30: Bool = false         // 30 FPS modu: daha az güç, hareket daha az akıcı

    init() {}
    init(from decoder: Decoder) throws {   // eski kayıtlarda olmayan alanlar varsayılana düşsün
        let c = try decoder.container(keyedBy: CodingKeys.self)
        let d = CRTParams.defaults
        func v<T: Decodable>(_ k: CodingKeys, _ def: T) -> T { (try? c.decodeIfPresent(T.self, forKey: k)) ?? def }
        curvature = v(.curvature, d.curvature); scanline = v(.scanline, d.scanline); mask = v(.mask, d.mask)
        pixelSize = v(.pixelSize, d.pixelSize); flicker = v(.flicker, d.flicker); vignette = v(.vignette, d.vignette)
        chroma = v(.chroma, d.chroma); bloom = v(.bloom, d.bloom); noise = v(.noise, d.noise)
        brightness = v(.brightness, d.brightness); saturation = v(.saturation, d.saturation)
        rollBand = v(.rollBand, d.rollBand); cornerRadius = v(.cornerRadius, d.cornerRadius)
        mono = v(.mono, d.mono); tint = v(.tint, d.tint); jitter = v(.jitter, d.jitter)
        renderScale = v(.renderScale, d.renderScale)
        flickerSpeed = v(.flickerSpeed, d.flickerSpeed)
        warp = v(.warp, d.warp)
        fps30 = v(.fps30, d.fps30)
    }
    static let defaults = CRTParams()
}

enum Preset: String, CaseIterable, Identifiable {
    case subtle = "Hafif"
    case classic = "Standart TV"
    case arcade = "Atari Salonu"
    case broken = "Eski Bozuk TV"
    case green = "Yeşil Fosfor Monitör"
    case amber = "Kehribar Monitör"

    var id: String { rawValue }

    var params: CRTParams {
        var p = CRTParams()
        switch self {
        case .subtle:
            p.curvature = 0.15; p.scanline = 0.25; p.mask = 0.15; p.pixelSize = 1
            p.flicker = 0.15; p.vignette = 0.25; p.chroma = 0.12; p.bloom = 0.15
            p.noise = 0.05; p.brightness = 1.05; p.rollBand = 0.0; p.cornerRadius = 0.25
        case .classic:
            break
        case .arcade:
            p.curvature = 0.55; p.scanline = 0.70; p.mask = 0.55; p.pixelSize = 3
            p.flicker = 0.25; p.vignette = 0.55; p.chroma = 0.35; p.bloom = 0.55
            p.noise = 0.10; p.brightness = 1.25; p.saturation = 1.25; p.rollBand = 0.1
            p.cornerRadius = 0.6
        case .broken:
            p.curvature = 0.65; p.scanline = 0.6; p.mask = 0.4; p.pixelSize = 2
            p.flicker = 0.9; p.flickerSpeed = 7; p.vignette = 0.8; p.chroma = 0.9; p.bloom = 0.4
            p.noise = 0.6; p.brightness = 1.15; p.saturation = 0.75; p.rollBand = 0.9
            p.cornerRadius = 0.7; p.jitter = 0.6
        case .green:
            p.curvature = 0.45; p.scanline = 0.6; p.mask = 0.0; p.pixelSize = 2
            p.bloom = 0.6; p.mono = 1.0; p.tint = 0; p.chroma = 0.0; p.brightness = 1.2
        case .amber:
            p.curvature = 0.45; p.scanline = 0.6; p.mask = 0.0; p.pixelSize = 2
            p.bloom = 0.6; p.mono = 1.0; p.tint = 1; p.chroma = 0.0; p.brightness = 1.2
        }
        return p
    }
}

final class CRTSettings: ObservableObject {
    static let shared = CRTSettings()
    private let key = "crtParams"

    @Published var params: CRTParams {
        didSet { save() }
    }

    private init() {
        if let data = UserDefaults.standard.data(forKey: key),
           let p = try? JSONDecoder().decode(CRTParams.self, from: data) {
            params = p
        } else {
            params = CRTParams()
        }
    }

    /// Sıfırlama düğmelerinin döndüğü temel ayar: Standart TV
    static let base = Preset.classic.params

    func apply(_ preset: Preset) {
        var p = preset.params
        p.renderScale = params.renderScale   // kalite ve FPS hazır ayardan değil kullanıcıdan gelir
        p.fps30 = params.fps30
        params = p
    }

    private func save() {
        if let data = try? JSONEncoder().encode(params) {
            UserDefaults.standard.set(data, forKey: key)
        }
    }

    var tintRGB: (Float, Float, Float) {
        switch params.tint {
        case 0: return (0.25, 1.0, 0.35)
        case 1: return (1.0, 0.68, 0.15)
        default: return (0.92, 0.95, 1.0)
        }
    }
}
