// The Display card: resolution scale, movie framing and subtitles, and what the
// game does in the background.  Self-contained: its own settings, its own card,
// and apply() puts them into the engine's environment before Play.
import SwiftUI

final class DisplayOptions: ObservableObject {
    private enum Key {
        static let scale = "LauncherResolutionScale"     // NFSU2_RENDER: 0.5 | 0.75 | 1 | 1.5 | 2
        static let framing = "LauncherMovieFraming"      // NFSU2_MOVIE: fit | fill | stretch
        static let subtitles = "LauncherMovieSubtitles"  // NFSU2_SUBTITLES=1
        static let background = "LauncherBackground"     // NFSU2_BACKGROUND: pause | run
    }
    static let scales = ["0.5", "0.75", "1", "1.5", "2"]
    static let framings = ["fit", "fill", "stretch"]
    static let backgrounds = ["pause", "run"]
    private let defaults = UserDefaults.standard

    @Published var scale: String { didSet { defaults.set(scale, forKey: Key.scale) } }
    @Published var framing: String { didSet { defaults.set(framing, forKey: Key.framing) } }
    @Published var subtitles: Bool { didSet { defaults.set(subtitles, forKey: Key.subtitles) } }
    @Published var background: String { didSet { defaults.set(background, forKey: Key.background) } }

    init() {
        func pick(_ key: String, _ allowed: [String], _ fallback: String) -> String {
            let v = UserDefaults.standard.string(forKey: key) ?? fallback
            return allowed.contains(v) ? v : fallback
        }
        scale = pick(Key.scale, DisplayOptions.scales, "1")
        framing = pick(Key.framing, DisplayOptions.framings, "fit")
        subtitles = UserDefaults.standard.bool(forKey: Key.subtitles)
        background = pick(Key.background, DisplayOptions.backgrounds, "pause")
    }

    /// Engine: runtime/com.c (NFSU2_RENDER), movies.c (NFSU2_MOVIE, NFSU2_SUBTITLES),
    /// lifecycle.c (NFSU2_BACKGROUND).  A variable set by hand still wins (overwrite 0);
    /// the original values need none.
    func apply() {
        if scale != "1" { setenv("NFSU2_RENDER", "scale:" + scale, 0) }
        if framing != "fit" { setenv("NFSU2_MOVIE", framing, 0) }
        if subtitles { setenv("NFSU2_SUBTITLES", "1", 0) }
        if background != "pause" { setenv("NFSU2_BACKGROUND", background, 0) }
    }
}

struct DisplayCard: View {
    @ObservedObject var options: DisplayOptions

    private func scaleLabel(_ v: String) -> String {
        let pct = Int(((Double(v) ?? 1) * 100).rounded())
        return v == "1" ? "100% (original)" : "\(pct)%"
    }
    private func framingLabel(_ v: String) -> String {
        switch v {
        case "fit": return "Fit (original)"
        case "fill": return "Fill the screen"
        default: return "Stretch"
        }
    }
    private func backgroundLabel(_ v: String) -> String {
        v == "pause" ? "Pause (original)" : "Keep running"
    }

    private func row<Control: View>(_ title: String, _ detail: String, @ViewBuilder control: () -> Control) -> some View {
        HStack(alignment: .center) {
            VStack(alignment: .leading, spacing: 1) {
                Text(title).font(.system(size: 12.5)).foregroundColor(Theme.text)
                Text(detail).font(.system(size: 11)).foregroundColor(Theme.dim)
                    .fixedSize(horizontal: false, vertical: true)
            }
            Spacer(minLength: 8)
            control()
        }
    }

    var body: some View {
        Card("Display") {
            row("Resolution scale", "With the game's Screen resolution, draws this share of the window's pixels. Lower is faster, higher is sharper.") {
                Picker("", selection: $options.scale) {
                    ForEach(DisplayOptions.scales, id: \.self) { Text(scaleLabel($0)).tag($0) }
                }
                .labelsHidden().fixedSize()
            }
            row("Movie framing", "How the movies fill a wide window. Fit keeps black bars at the sides, Fill crops the top and bottom.") {
                Picker("", selection: $options.framing) {
                    ForEach(DisplayOptions.framings, id: \.self) { Text(framingLabel($0)).tag($0) }
                }
                .labelsHidden().fixedSize()
            }
            row("Movie subtitles", "For game languages whose text has the movies' lines. Off: as in the original game.") {
                Toggle("", isOn: $options.subtitles).labelsHidden().toggleStyle(SwitchToggleStyle())
            }
            row("In the background", "When you switch to another app. The original game pauses, as on Windows.") {
                Picker("", selection: $options.background) {
                    ForEach(DisplayOptions.backgrounds, id: \.self) { Text(backgroundLabel($0)).tag($0) }
                }
                .labelsHidden().fixedSize()
            }
        }
    }
}
