// Finding and checking the game files, and the small settings the launcher owns.
//
// The search order is the same as the engine's (runtime/bundle.m, app_find_game):
// data inside the bundle, the folder chosen before, next to the app, its parent
// folder, a few usual places in the home folder.  The engine gets the exact
// SPEED2.EXE the launcher checked through NFSU2_DATA.
import Foundation
import CryptoKit

/// A build of SPEED2.EXE the port has an engine for (README "Game versions").
struct ExeBuild: Equatable {
    let name: String
    let size: UInt64
    let sha256: String
    let engineSuffix: String      // Contents/MacOS/nfsu2-engine<suffix>[-hd]
}

enum SupportedExe {
    static let builds = [
        ExeBuild(name: "European v1.2", size: 4_788_224,
                 sha256: "8f6a9ae2c4cfa01181d2fd755d99c6f4b7103f60273908ea1de1e719dfe2a297", engineSuffix: ""),
        ExeBuild(name: "North American v1.2", size: 4_800_512,
                 sha256: "f9dd86c054878ce6276beb07c1fd61874f7a1e4bf1f241b084c65b73e24168a7", engineSuffix: "-na"),
    ]
    static let names = ["SPEED2.EXE", "speed2.exe", "Speed2.exe"]
}

struct GameLocation: Equatable {
    let exe: URL
    let embedded: Bool
    var build: ExeBuild? = nil    // set by Locator.check
    var folder: URL { exe.deletingLastPathComponent() }
}

enum GameState: Equatable {
    case searching
    case notFound
    case ready(GameLocation)
    case unsupported(GameLocation, UInt64)    // exe size in bytes
}

enum Paths {
    static var home: URL { FileManager.default.homeDirectoryForCurrentUser }
    static var bundle: URL { Bundle.main.bundleURL }
    static var resources: URL { bundle.appendingPathComponent("Contents/Resources") }
    static var embeddedGame: URL { resources.appendingPathComponent("Game") }
    static var macOS: URL { bundle.appendingPathComponent("Contents/MacOS") }
    static var saves: URL { home.appendingPathComponent("Library/Application Support/NFSU2 Saves") }
    static var logs: URL { home.appendingPathComponent("Library/Logs/NFSU2") }
    static var registry: URL { home.appendingPathComponent(".nfsu2_registry") }

    /// The engine binary for a build of SPEED2.EXE (nil: the European one).
    static func engine(_ build: ExeBuild?, hd: Bool) -> URL {
        macOS.appendingPathComponent("nfsu2-engine" + (build?.engineSuffix ?? "") + (hd ? "-hd" : ""))
    }
    static func hasEngine(_ build: ExeBuild?) -> Bool {
        let fm = FileManager.default
        return fm.isExecutableFile(atPath: engine(build, hd: false).path)
            || fm.isExecutableFile(atPath: engine(build, hd: true).path)
    }
}

enum Prefs {
    // Shared with the engine (same bundle id, same defaults domain).
    static let gameFolder = "OyunDizini"          // name kept for existing installs
    static let fullscreen = "NFSUFullScreen"
    // Launcher only.
    static let engine = "LauncherEngine"           // "original" | "hd"
    static let showAtStartup = "LauncherShowAtStartup"
    static let wideHUD = "LauncherWideHUD"         // HUDPOS=1 for the engine
    static let online = "LauncherOnline"           // LAN and Online through a server
    static let server = "LauncherServer"
    static let playerName = "LauncherPlayerName"
    static let roamRoom = "LauncherRoamRoom"
    static let quickChat = "LauncherQuickChat"     // NFSU2_ROAM_SAY=1 for the engine
    static let quickChatGroups = "LauncherQuickChatGroups"     // [String] x 4 (also Game Tools')
    static let quickChatPhrases = "LauncherQuickChatPhrases"   // [Int] x 16, phrase numbers (also Game Tools')
    // Also written by the engine's Game Tools panel (runtime/gametools.m) while the game runs.
    static let freeRoam = "LauncherFreeRoam"       // "off" | "solid" | "ghost"
    static let roamCrew = "LauncherRoamCrew"
    static let roamCrewColours = "LauncherRoamCrewColours"     // "rrggbb,..." for the crews in order
}

/* Online play goes through a relay server (th0mk's nfsu2-web server, the only
 * one known so far); off, the game's LAN is the Mac's own network. */
enum OnlineSettings {
    static let defaultServer = "wss://nfsu2.xyz/lan"

    static func isLoopback(_ host: String) -> Bool {
        if ["localhost", "::1", "[::1]"].contains(host.lowercased()) { return true }
        let parts = host.split(separator: ".", omittingEmptySubsequences: false)
        return parts.count == 4 && parts.first == "127" && parts.allSatisfy {
            !$0.isEmpty && $0.utf8.allSatisfy { (48...57).contains($0) } && (UInt($0) ?? 256) <= 255
        }
    }
    /* wss://, or ws:// to this Mac only (a local test server) */
    static func validServer(_ text: String) -> Bool {
        guard !text.isEmpty, !text.contains(where: { $0.isWhitespace }),
              let c = URLComponents(string: text), let host = c.host, !host.isEmpty,
              c.user == nil, c.password == nil, c.fragment == nil,
              c.port == nil || (1...65535).contains(c.port!) else { return false }
        return c.scheme == "wss" || (c.scheme == "ws" && isLoopback(host))
    }
    /* what the server accepts as a name: 3-15 letters, digits, _ or - */
    static func validName(_ name: String) -> Bool {
        (3...15).contains(name.utf8.count) && name.utf8.allSatisfy {
            (65...90).contains($0) || (97...122).contains($0) || (48...57).contains($0) || $0 == 95 || $0 == 45
        }
    }
    static func error(server: String, name: String) -> String? {
        if !validServer(server) { return "Use a wss:// server address (ws:// only for a server on this Mac)." }
        if !validName(name) { return "Enter a player name: 3-15 letters, numbers, _ or -." }
        return nil
    }
    /* a free-roam room or crew: up to 24 printable ASCII characters (the game
     * shows no others), empty for none */
    static func validTag(_ text: String) -> Bool {
        text.utf8.count <= 24 && text.utf8.allSatisfy { (32...126).contains($0) }
    }
    /* crews: up to four such names by commas (Game Tools sets up to four) */
    static func validCrews(_ text: String) -> Bool {
        let parts = text.split(separator: ",", omittingEmptySubsequences: false)
        return parts.count <= 4 && parts.allSatisfy { validTag($0.trimmingCharacters(in: .whitespaces)) }
    }
    /* the crews' colours as Game Tools keeps them: rrggbb by commas */
    static func validColours(_ text: String) -> Bool {
        let parts = text.split(separator: ",", omittingEmptySubsequences: false)
        return !text.isEmpty && parts.count <= 4 && parts.allSatisfy { $0.count == 6 && $0.allSatisfy { $0.isHexDigit } }
    }
}

enum Locator {
    static func exeIn(_ dir: URL) -> URL? {
        for n in SupportedExe.names {
            let u = dir.appendingPathComponent(n)
            var isDir: ObjCBool = false
            if FileManager.default.fileExists(atPath: u.path, isDirectory: &isDir), !isDir.boolValue { return u }
        }
        return nil
    }

    /// The folder itself or up to two levels below it ("...Clean Edition/Need for Speed Underground 2").
    static func find(under dir: URL, depth: Int = 2) -> URL? {
        if let e = exeIn(dir) { return e }
        guard depth > 0,
              let kids = try? FileManager.default.contentsOfDirectory(
                at: dir, includingPropertiesForKeys: [.isDirectoryKey, .isPackageKey],
                options: [.skipsHiddenFiles]) else { return nil }
        for k in kids.sorted(by: { $0.lastPathComponent < $1.lastPathComponent }) {
            let v = try? k.resourceValues(forKeys: [.isDirectoryKey, .isPackageKey])
            guard v?.isDirectory == true, v?.isPackage != true else { continue }
            if let e = find(under: k, depth: depth - 1) { return e }
        }
        return nil
    }

    static func locate() -> GameLocation? {
        if let env = ProcessInfo.processInfo.environment["NFSU2_DATA"], !env.isEmpty {
            let u = URL(fileURLWithPath: env)
            var isDir: ObjCBool = false
            if FileManager.default.fileExists(atPath: u.path, isDirectory: &isDir) {
                if !isDir.boolValue { return GameLocation(exe: u, embedded: false) }
                if let e = find(under: u) { return GameLocation(exe: e, embedded: false) }
            }
        }
        if let e = find(under: Paths.embeddedGame) { return GameLocation(exe: e, embedded: true) }
        if let saved = UserDefaults.standard.string(forKey: Prefs.gameFolder),
           let e = find(under: URL(fileURLWithPath: saved)) { return GameLocation(exe: e, embedded: false) }
        let besideApp = Paths.bundle.deletingLastPathComponent()
        for d in [besideApp, besideApp.deletingLastPathComponent()] {
            if let e = find(under: d) { return GameLocation(exe: e, embedded: false) }
        }
        for rel in ["Library/Application Support/NFSU2",
                    "Documents/Need for Speed Underground 2",
                    "Downloads/Need for Speed Underground 2",
                    "Desktop/Need for Speed Underground 2"] {
            if let e = find(under: Paths.home.appendingPathComponent(rel)) {
                return GameLocation(exe: e, embedded: false)
            }
        }
        return nil
    }

    static func fileSize(_ u: URL) -> UInt64 {
        ((try? FileManager.default.attributesOfItem(atPath: u.path))?[.size] as? NSNumber)?.uint64Value ?? 0
    }

    /// Which supported build this SPEED2.EXE is, if any.
    static func identify(_ exe: URL) -> ExeBuild? {
        let size = fileSize(exe)
        guard SupportedExe.builds.contains(where: { $0.size == size }),
              let data = try? Data(contentsOf: exe, options: .mappedIfSafe) else { return nil }
        let hex = SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
        return SupportedExe.builds.first { $0.sha256 == hex }
    }

    /// Ready when the file is a supported build and this app has its engine.
    static func check(_ loc: GameLocation) -> GameState {
        var l = loc
        l.build = identify(loc.exe)
        if l.build == nil && ProcessInfo.processInfo.environment["NFSU2_ANY_EXE"] == "1" {
            l.build = SupportedExe.builds[0]
        }
        guard let b = l.build, Paths.hasEngine(b) else { return .unsupported(l, fileSize(loc.exe)) }
        return .ready(l)
    }
}

enum Registry {
    /// Forget the saved graphics settings so the game picks settings for this Mac
    /// again on its next start (its own first-run detection).  Saves untouched.
    static func resetGraphics() throws {
        let u = Paths.registry
        guard let text = try? String(contentsOf: u, encoding: .utf8) else { return }
        let kept = text.split(separator: "\n", omittingEmptySubsequences: true).filter { line in
            !(line.hasPrefix("d g_") || line.hasPrefix("s g_") || line.hasPrefix("d NotFirstTime="))
        }
        try (kept.joined(separator: "\n") + "\n").write(to: u, atomically: true, encoding: .utf8)
    }
}

func formatBytes(_ n: Int64) -> String {
    let f = ByteCountFormatter()
    f.countStyle = .file
    return f.string(fromByteCount: n)
}
