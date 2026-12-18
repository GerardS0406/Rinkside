// The Finder entry point for the Apple Silicon client.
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
    panel.title = "RinkSide • Locate Game"
    panel.message = "Choose the extracted game folder containing default.xex and _compiled."
    panel.canChooseDirectories = true
    panel.canChooseFiles = false
    panel.allowsMultipleSelection = false
    while panel.runModal() == .OK, let url = panel.url {
        if let problem = validationError(url) {
            let alert = NSAlert()
            alert.messageText = "RinkSide could not open this installation"
            alert.informativeText = problem
            alert.runModal()
            continue
        }
        try url.path.write(to: savedPath, atomically: true, encoding: .utf8)
        return url
    }
    exit(0)
}

func localAddresses() -> String {
    var first: UnsafeMutablePointer<ifaddrs>?
    guard getifaddrs(&first) == 0, let first else { return "" }
    defer { freeifaddrs(first) }
    var ips = [String]()
    var next: UnsafeMutablePointer<ifaddrs>? = first
    while let entry = next {
        next = entry.pointee.ifa_next
        guard let address = entry.pointee.ifa_addr, address.pointee.sa_family == AF_INET,
              entry.pointee.ifa_flags & UInt32(IFF_UP | IFF_LOOPBACK) == UInt32(IFF_UP) else { continue }
        var buffer = [CChar](repeating: 0, count: Int(NI_MAXHOST))
        if getnameinfo(address, socklen_t(address.pointee.sa_len), &buffer, socklen_t(buffer.count),
                       nil, 0, NI_NUMERICHOST) == 0 {
            ips.append(String(cString: buffer))
        }
    }
    return ips.isEmpty ? "" : "\n\nThis Mac  " + ips.joined(separator: "  ·  ")
}

// Keep credentials in the launcher. The game needs only the short-lived
// game ticket and the two names the server uses for display and identity.
final class NoRedirects: NSObject, URLSessionTaskDelegate {
    func urlSession(_ session: URLSession, task: URLSessionTask,
                    willPerformHTTPRedirection response: HTTPURLResponse,
                    newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
        completionHandler(nil)
    }
}

struct ServerLogin: Decodable {
    let username: String
    let id_name: String
    let token: String
}
struct GameTicket: Decodable { let ticket: String }
struct GameIdentity {
    let name: String
    let id: String
    let ticket: String
}

func requestIdentity(server: URL, name: String, password: String) async throws -> GameIdentity {
    let config = URLSessionConfiguration.ephemeral
    config.timeoutIntervalForResource = 15
    config.urlCredentialStorage = nil
    let session = URLSession(configuration: config, delegate: NoRedirects(), delegateQueue: nil)
    defer { session.invalidateAndCancel() }
    func post<T: Decodable>(_ route: String, _ fields: [String: String], token: String? = nil) async throws -> T {
        var request = URLRequest(url: server.appendingPathComponent(route))
        request.httpMethod = "POST"
        request.setValue("application/json", forHTTPHeaderField: "Content-Type")
        if let token { request.setValue("Bearer " + token, forHTTPHeaderField: "Authorization") }
        request.httpBody = try JSONEncoder().encode(fields)
        let (data, response) = try await session.data(for: request)
        guard (response as? HTTPURLResponse)?.statusCode == 200 else {
            throw URLError(.userAuthenticationRequired)
        }
        return try JSONDecoder().decode(T.self, from: data)
    }
    let login: ServerLogin = try await post("api/login", ["username": name, "password": password])
    let result: GameTicket = try await post("api/game-ticket", ["platform": "macos", "version": "0.2"],
                                            token: login.token)
    guard login.username.caseInsensitiveCompare(name) == .orderedSame,
          login.id_name.range(of: "^[A-Za-z0-9_]{1,15}$", options: .regularExpression) != nil,
          (1...64).contains(result.ticket.utf8.count), !result.ticket.utf8.contains(0) else {
        throw URLError(.cannotParseResponse)
    }
    return GameIdentity(name: login.username, id: login.id_name, ticket: result.ticket)
}

@MainActor
func signIn(server: URL, name: String, password: String) -> GameIdentity? {
    let wait = NSAlert()
    wait.messageText = "Signing in to RinkSide…"
    wait.informativeText = server.absoluteString
    wait.addButton(withTitle: "Cancel").keyEquivalent = "\u{1b}"
    var result: Result<GameIdentity, Error>?
    let task = Task {
        do { result = .success(try await requestIdentity(server: server, name: name, password: password)) }
        catch { result = .failure(error) }
    }
    let modal = NSApp.beginModalSession(for: wait.window)
    while result == nil && NSApp.runModalSession(modal) == .continue {
        RunLoop.current.run(until: Date(timeIntervalSinceNow: 0.05))
    }
    NSApp.endModalSession(modal)
    wait.window.orderOut(nil)
    guard let result else { task.cancel(); return nil }
    switch result {
    case .success(let identity): return identity
    case .failure(let error):
        let message = NSAlert()
        message.messageText = "RinkSide sign-in failed"
        message.informativeText = "Check the account, server address and supported client version. " + error.localizedDescription
        message.runModal()
        return nil
    }
}

@MainActor
func chooseServer() -> String? {
    let panel = NSAlert()
    panel.messageText = "Private Server • Experimental"
    panel.informativeText = "Use your account on a trusted private RinkSide server. Enter its HTTPS address and the game server’s IPv4 address. Use a separate password for testing."
    let api = NSTextField()
    api.placeholderString = "https://server.example"
    let password = NSSecureTextField()
    password.placeholderString = "Private server password"
    let player = NSTextField()
    player.placeholderString = "Player name"
    let host = NSTextField()
    host.placeholderString = "Server IPv4 address"
    let port = NSTextField(string: "47801")
    let grid = NSGridView(views: [
        [NSTextField(labelWithString: "Account API"), api],
        [NSTextField(labelWithString: "Player"), player],
        [NSTextField(labelWithString: "Password"), password],
        [NSTextField(labelWithString: "Server"), host],
        [NSTextField(labelWithString: "UDP tunnel"), port]
    ])
    for (field, label) in [(api, "Account API"), (player, "Player"), (password, "Password"),
                           (host, "Game server"), (port, "UDP tunnel")] {
        field.setAccessibilityLabel(label)
    }
    grid.column(at: 0).xPlacement = .trailing
    grid.column(at: 1).width = 215
    grid.rowSpacing = 8
    grid.frame.size = grid.fittingSize
    panel.accessoryView = grid
    panel.addButton(withTitle: "Connect")
    panel.addButton(withTitle: "Back").keyEquivalent = "\u{1b}"
    panel.window.initialFirstResponder = api
    while panel.runModal() == .alertFirstButtonReturn {
        let ip = host.stringValue.trimmingCharacters(in: .whitespacesAndNewlines)
        let name = player.stringValue.trimmingCharacters(in: .whitespacesAndNewlines)
        var parsed = in_addr()
        guard let server = URL(string: api.stringValue.trimmingCharacters(in: .whitespacesAndNewlines)),
              let domain = server.host, !domain.isEmpty,
              server.user == nil, server.password == nil, server.query == nil, server.fragment == nil,
              server.scheme == "https" || (server.scheme == "http" && domain == "127.0.0.1" && ip == domain),
              !password.stringValue.isEmpty,
              let number = UInt16(port.stringValue), number > 0,
              inet_pton(AF_INET, ip, &parsed) == 1, parsed.s_addr != 0,
              name.range(of: "^[A-Za-z0-9_]{3,15}$", options: .regularExpression) != nil else {
            let message = NSAlert()
            message.messageText = "Check your details"
            message.informativeText = "Enter an HTTPS URL, your username (3–15 letters, digits or underscores), password, server IPv4 address and UDP port (1–65535)."
            message.runModal()
            continue
        }
        let identity = signIn(server: server, name: name, password: password.stringValue)
        password.stringValue = ""
        guard let identity else { continue }
        setenv("NHL_ONLINE", "1", 1)
        setenv("NHL_ONLINE_SERVER", ip, 1)
        setenv("NHL_ONLINE_TUNNEL", ip + ":" + String(number), 1)
        setenv("NHL_PROFILE_NAME", identity.name, 1)
        setenv("NHL_ONLINE_TICKET", identity.ticket, 1)
        setenv("NHL_PROFILE_ID", identity.id, 1)
        return "Private Servers/" + ip + "/" + identity.id.lowercased()
    }
    return nil
}

// Direct play uses the original two-controller UDP mode. Both players need an
// identical install, a matching client and a new profile on their first game.
@MainActor
func chooseMode() -> String? {
    if let role = env["NHL_NETPLAY"], !role.isEmpty { return "Direct Play" }
    if env["NHL_ONLINE"] == "1" { return "Private Servers/CLI" }
    if env["NHL_VPAD_STDIN"] != nil || env["RINKSIDE_PROFILE"] != nil { return nil }
    NSApplication.shared.setActivationPolicy(.regular)
    NSApp.finishLaunching()
    NSApp.activate(ignoringOtherApps: true)
    let launcher = NSAlert()
    launcher.messageText = "RinkSide"
    launcher.informativeText = "Play locally, connect to a second player or join a private RinkSide server. Multiplayer is experimental."
    launcher.addButton(withTitle: "Play Offline")
    launcher.addButton(withTitle: "Direct Play…")
    launcher.addButton(withTitle: "Private Server…")
    launcher.addButton(withTitle: "Quit").keyEquivalent = "\u{1b}"
    let address = NSTextField()
    address.placeholderString = "Host IPv4 address"
    address.setAccessibilityLabel("Host IPv4 address")
    let port = NSTextField(string: "47700")
    port.setAccessibilityLabel("UDP port")
    let fields = NSStackView(views: [address, NSTextField(labelWithString: "UDP"), port])
    fields.frame = NSRect(x: 0, y: 0, width: 320, height: 30)
    fields.orientation = .horizontal
    port.widthAnchor.constraint(equalToConstant: 70).isActive = true
    let panel = NSAlert()
    panel.messageText = "Direct Play • Experimental"
    panel.informativeText = "Use the same game data and settings on a trusted network. Host as player 1 or enter the host’s address to join as player 2. Choose Play Now together. Games may fall out of sync." + localAddresses()
    panel.accessoryView = fields
    panel.addButton(withTitle: "Join")
    panel.addButton(withTitle: "Host")
    panel.addButton(withTitle: "Back").keyEquivalent = "\u{1b}"
    panel.window.initialFirstResponder = address
    while true {
        switch launcher.runModal() {
        case .alertFirstButtonReturn: return nil
        case .alertSecondButtonReturn: break
        case .alertThirdButtonReturn:
            if let name = chooseServer() { return name }
            continue
        default: exit(0)
        }
        while true {
            let response = panel.runModal()
            if response != .alertFirstButtonReturn && response != .alertSecondButtonReturn { break }
            let ip = address.stringValue.trimmingCharacters(in: .whitespacesAndNewlines)
            var parsed = in_addr()
            let host = response == .alertSecondButtonReturn
            guard let number = UInt16(port.stringValue), number > 0,
                  host || (inet_pton(AF_INET, ip, &parsed) == 1 && parsed.s_addr != 0) else {
                let problem = NSAlert()
                problem.messageText = "Check the connection details"
                problem.informativeText = "Enter a UDP port from 1 to 65535. To join, enter the host’s IPv4 address."
                problem.runModal()
                continue
            }
            setenv("NHL_NETPLAY", host ? "host" : "join:" + ip, 1)
            setenv("NHL_NETPLAY_PORT", String(number), 1)
            return "Direct Play"
        }
    }
}

do {
    try files.createDirectory(at: profile, withIntermediateDirectories: true)
    let mode = MainActor.assumeIsolated { chooseMode() }
    let game = try chooseGame()
    let profile = env["RINKSIDE_PROFILE"] == nil
        ? mode.map { profile.appendingPathComponent($0) } ?? profile : profile
    try files.createDirectory(at: profile, withIntermediateDirectories: true)
    if mode == "Direct Play" {
        unsetenv("NHL_ONLINE")
        // Diagnostic memory dumps are platform-specific. Timing must match the PC.
        setenv("NHL_NETPLAY_HASH_EVERY", "0", 0)
        setenv("NHL_NETPLAY_FPS", "30", 0)
        setenv("NHL_NETPLAY_CLOCK", "quantized", 0)
    }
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
        "--ui.title=RinkSide", "--ui.window_width=640", "--ui.window_height=360"
    ]
    var argv = args.map { strdup($0) } + [nil]
    execv(executable, &argv)
    throw POSIXError(POSIXErrorCode(rawValue: errno) ?? .EIO)
} catch {
    NSApplication.shared.setActivationPolicy(.regular)
    NSAlert(error: error).runModal()
    exit(1)
}
