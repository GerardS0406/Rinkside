// The Finder entry point for the offline Apple Silicon client.
import AppKit
import CryptoKit

let files = FileManager.default
let env = ProcessInfo.processInfo.environment
let bundle = Bundle.main.bundleURL
let support = files.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
let profile = env["RINKSIDE_PROFILE"].map { URL(fileURLWithPath: $0) }
    ?? support.appendingPathComponent("RinkSide Mac")
let savedPath = profile.appendingPathComponent("game-path.txt")
let expected = "d818eb15775c1fee34b057b0fc494b211535d07123230ee45bd7d40991c55624"

func validationError(_ game: URL) -> String? {
    guard let image = try? Data(contentsOf: game.appendingPathComponent("default.xex"),
                                options: .mappedIfSafe) else {
        return "Choose the game folder containing default.xex."
    }
    guard SHA256.hash(data: image).map({ String(format: "%02x", $0) }).joined() == expected else {
        return "This copy of default.xex differs from the supported unmodified disc."
    }
    for file in ["boot.big", "cache.big", "_compiled/db/nhlng.db"] {
        if !files.fileExists(atPath: game.appendingPathComponent(file).path) {
            return "Missing \(file). Choose a complete, extracted RinkSide installation."
        }
    }
    return nil
}

func chooseGame() throws -> URL {
    if let override = env["RINKSIDE_GAME"] {
        let url = URL(fileURLWithPath: override)
        if let problem = validationError(url) {
            FileHandle.standardError.write(Data((problem + "\n").utf8))
            exit(2)
        }
        return url
    }
    let parent = bundle.deletingLastPathComponent()
    let saved = try? String(contentsOf: savedPath, encoding: .utf8)
    let candidates = [saved.map { URL(fileURLWithPath: $0) },
                      parent.appendingPathComponent("game"),
                      parent.appendingPathComponent("RinkSide Library/NHL Legacy/game")]
    if !NSEvent.modifierFlags.contains(.option) {
        for case let url? in candidates where validationError(url) == nil { return url }
    }

    NSApplication.shared.setActivationPolicy(.regular)
    NSApp.activate(ignoringOtherApps: true)
    let panel = NSOpenPanel()
    panel.title = "Locate NHL Legacy"
    panel.message = "Choose the extracted game folder containing default.xex and _compiled."
    panel.canChooseDirectories = true
    panel.canChooseFiles = false
    panel.allowsMultipleSelection = false
    while panel.runModal() == .OK, let url = panel.url {
        if let problem = validationError(url) {
            let alert = NSAlert()
            alert.messageText = "Unable to open NHL Legacy"
            alert.informativeText = problem
            alert.runModal()
            continue
        }
        try url.path.write(to: savedPath, atomically: true, encoding: .utf8)
        return url
    }
    exit(0)
}

do {
    try files.createDirectory(at: profile, withIntermediateDirectories: true)
    let game = try chooseGame()
    let executable = bundle.appendingPathComponent("Contents/MacOS/nhllegacy").path
    guard files.changeCurrentDirectoryPath(profile.path) else {
        throw CocoaError(.fileWriteNoPermission)
    }
    // Two guest refresh ticks per replay frame, as in the 60 fps game setting.
    setenv("REX_UI_VIDEO_MODE_REFRESH_RATE", "120", 0)
    setenv("XE_METAL_RESOLVE_COMMIT_MIN_DRAWS", "96", 0)
    setenv("XE_METAL_RESOLVE_WATCH_SCOPE", "range", 0)
    setenv("XE_METAL_DEFER_RESOLVE_READBACK", "1", 0)
    setenv("XE_METAL_ARCHIVE_SAVE_INTERVAL_S", "30", 0)
    let args = [
        executable, "--app.root=\(profile.path)", "--app.cache_root=\(profile.path)/cache",
        "--app.user_root=\(profile.path)/user", "--title.game_root=\(game.path)",
        "--gpu.driver=metal", "--gpu.vsync=true", "--apu.max_queued_frames=24",
        "--runtime.title_memory_mb=0", "--runtime.protect_zero=false",
        "--gpu.xenos.allow_invalid_fetch_constants=true",
        "--gpu.xenos.execute_unclipped_draw_vs_on_cpu=true",
        "--gpu.metal.gpu_allow_invalid_fetch_constants=true",
        "--ui.window_width=640", "--ui.window_height=360"
    ]
    var argv = args.map { strdup($0) } + [nil]
    execv(executable, &argv)
    throw POSIXError(POSIXErrorCode(rawValue: errno) ?? .EIO)
} catch {
    NSApplication.shared.setActivationPolicy(.regular)
    NSAlert(error: error).runModal()
    exit(1)
}
