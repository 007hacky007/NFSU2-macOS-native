// Music: the game's own soundtrack, or the player's music folder through EA Trax
// (engine: runtime/radio.c and radio_native.m, NFSU2_RADIO / NFSU2_MUSIC_FOLDER).
import AppKit
import SwiftUI

final class MusicSettings: ObservableObject {
    enum Source: String { case game, folder }

    @Published var source: Source { didSet { defaults.set(source.rawValue, forKey: Self.sourceKey) } }
    @Published var folder: String { didSet { defaults.set(folder, forKey: Self.folderKey) } }
    private var setEnv = false           // NFSU2_RADIO / NFSU2_MUSIC_FOLDER were set by us (not by the caller)

    private let defaults = UserDefaults.standard
    private static let sourceKey = "LauncherMusicSource"    // "game" | "folder"
    private static let folderKey = "LauncherMusicFolder"

    init() {
        source = Source(rawValue: defaults.string(forKey: Self.sourceKey) ?? "") ?? .game
        folder = defaults.string(forKey: Self.folderKey) ?? ""
    }

    var folderExists: Bool {
        var dir: ObjCBool = false
        return folder.hasPrefix("/") && FileManager.default.fileExists(atPath: folder, isDirectory: &dir) && dir.boolValue
    }

    /// The picker's "Music folder" with no folder yet asks for one; cancelled, it goes back to the game's music.
    func pick(_ s: Source) {
        if s == .folder && !folderExists && !chooseFolder() { source = .game; return }
        source = s
    }

    @discardableResult
    func chooseFolder() -> Bool {
        let p = NSOpenPanel()
        p.canChooseFiles = false
        p.canChooseDirectories = true
        p.allowsMultipleSelection = false
        p.prompt = "Choose"
        p.message = "Choose a folder of music to play through EA Trax instead of the game's soundtrack."
        if folderExists { p.directoryURL = URL(fileURLWithPath: folder) }
        guard p.runModal() == .OK, let dir = p.url else { return false }
        folder = dir.path
        source = .folder
        return true
    }

    /// For play(): an NFSU2_RADIO given by the caller wins; otherwise the variables follow the picker.
    func applyEnvironment() {
        guard setEnv || ProcessInfo.processInfo.environment["NFSU2_RADIO"] == nil else { return }
        if source == .folder && folderExists {
            setenv("NFSU2_RADIO", "1", 1)
            setenv("NFSU2_MUSIC_FOLDER", folder, 1)
            setEnv = true
        } else if setEnv {
            unsetenv("NFSU2_RADIO"); unsetenv("NFSU2_MUSIC_FOLDER"); setEnv = false
        }
    }
}

struct MusicCard: View {
    @ObservedObject var music: MusicSettings
    var body: some View {
        Card("Music") {
            Picker("", selection: Binding(get: { music.source }, set: { music.pick($0) })) {
                Text("Game soundtrack (original)").tag(MusicSettings.Source.game)
                Text("Music folder").tag(MusicSettings.Source.folder)
            }
            .pickerStyle(SegmentedPickerStyle())
            .labelsHidden()
            .fixedSize()
            HStack(alignment: .center, spacing: 12) {
                Text(music.folder.isEmpty ? "No folder chosen" : music.folder)
                    .font(.system(size: 11.5)).foregroundColor(Theme.text)
                    .lineLimit(1).truncationMode(.middle)
                Spacer(minLength: 6)
                Button(music.folder.isEmpty ? "Choose Folder…" : "Change Folder…") { music.chooseFolder() }
                    .buttonStyle(SecondaryButtonStyle())
            }
            Text(detail).font(.system(size: 11)).foregroundColor(Theme.dim)
                .fixedSize(horizontal: false, vertical: true)
        }
    }

    private var detail: String {
        if music.source == .game { return "The game's own EA Trax songs, as in the original game." }
        if !music.folderExists { return "This folder is not there, so the game plays its own songs. Choose another folder." }
        return "EA Trax plays the files in this folder (WAV, MP3, AAC/M4A, FLAC and more) with their artist and title. Local files only; the game's music volume and pause still apply, and files that do not play are skipped. While playing: app menu › Music."
    }
}
