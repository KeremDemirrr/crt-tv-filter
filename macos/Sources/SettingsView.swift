import SwiftUI

struct SettingsView: View {
    @ObservedObject var s = CRTSettings.shared
    private let base = CRTSettings.base

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            HStack {
                Text("Hazır ayar")
                Spacer()
                Menu("Seç…") {
                    ForEach(Preset.allCases) { pr in
                        Button(pr.rawValue) { s.apply(pr) }
                    }
                }
                .frame(width: 140)
                Button("Tümünü sıfırla") { s.apply(.classic) }
            }

            Picker("Kalite", selection: $s.params.renderScale) {
                Text("Hızlı (1x)").tag(1.0)
                Text("Retina (2x)").tag(2.0)
            }.pickerStyle(.segmented)

            HStack {
                Toggle("30 FPS modu (daha az güç ve ısı, hareket daha az akıcı)", isOn: $s.params.fps30)
                Spacer()
                resetButton(changed: s.params.fps30 != base.fps30) { s.params.fps30 = base.fps30 }
            }

            GroupBox("Tüp") {
                VStack(spacing: 6) {
                    row("Kavis", \.curvature, 0...1)
                    HStack {
                        Toggle("Görüntüyü bük (imleç de bükülerek çizilir)", isOn: $s.params.warp)
                        Spacer()
                        resetButton(changed: s.params.warp != base.warp) { s.params.warp = base.warp }
                    }
                    row("Köşe yuvarlaklığı", \.cornerRadius, 0...1)
                    row("Vinyet", \.vignette, 0...1.5)
                }.padding(6)
            }

            GroupBox("Görüntü") {
                VStack(spacing: 6) {
                    row("Piksel boyutu", \.pixelSize, 1...8, step: 0.5, fmt: "%.1f")
                    row("Tarama çizgisi", \.scanline, 0...1)
                    row("Gölge maskesi (RGB)", \.mask, 0...1)
                    row("Renk sapması", \.chroma, 0...1)
                    row("Parlama (bloom)", \.bloom, 0...1)
                    row("Parlaklık", \.brightness, 0.5...1.8)
                    row("Doygunluk", \.saturation, 0...2)
                }.padding(6)
            }

            GroupBox("Analog kusurlar") {
                VStack(spacing: 6) {
                    row("Titreme (flicker)", \.flicker, 0...1)
                    row("Titreme hızı (Hz)", \.flickerSpeed, 1...30, step: 1, fmt: "%.0f")
                    row("Parazit", \.noise, 0...1)
                    row("Yuvarlanan bant", \.rollBand, 0...1)
                    row("Sinyal kayması", \.jitter, 0...1)
                }.padding(6)
            }

            GroupBox("Monokrom") {
                VStack(spacing: 6) {
                    row("Fosfor miktarı", \.mono, 0...1)
                    HStack {
                        Picker("Renk", selection: $s.params.tint) {
                            Text("Yeşil").tag(0)
                            Text("Kehribar").tag(1)
                            Text("Beyaz").tag(2)
                        }.pickerStyle(.segmented)
                        resetButton(changed: s.params.tint != base.tint) { s.params.tint = base.tint }
                    }
                }.padding(6)
            }

            Text("Aç/Kapat: ⌃⌥⌘C   ·   ↺ düğmesi o ayarı Standart TV değerine döndürür")
                .font(.footnote)
                .foregroundStyle(.secondary)
        }
        .padding(18)
        .frame(width: 460)
    }

    private func row(_ title: String, _ kp: WritableKeyPath<CRTParams, Double>, _ range: ClosedRange<Double>,
                     step: Double? = nil, fmt: String = "%.2f") -> some View {
        let binding = Binding<Double>(get: { s.params[keyPath: kp] },
                                      set: { s.params[keyPath: kp] = $0 })
        return HStack {
            Text(title).frame(width: 150, alignment: .leading)
            if let step {
                Slider(value: binding, in: range, step: step)
            } else {
                Slider(value: binding, in: range)
            }
            Text(String(format: fmt, binding.wrappedValue))
                .monospacedDigit()
                .frame(width: 40, alignment: .trailing)
                .foregroundStyle(.secondary)
            resetButton(changed: abs(s.params[keyPath: kp] - base[keyPath: kp]) > 0.0001) {
                s.params[keyPath: kp] = base[keyPath: kp]
            }
        }
    }

    private func resetButton(changed: Bool, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Image(systemName: "arrow.counterclockwise")
        }
        .buttonStyle(.borderless)
        .help("Standart TV değerine döndür")
        .disabled(!changed)
        .opacity(changed ? 1 : 0.3)
        .frame(width: 18)
    }
}
