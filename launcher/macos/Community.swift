import AppKit

struct LobbySnapshot: Decodable {
    struct Player: Decodable { let username: String }
    struct Room: Decodable {
        let name, kind: String
        let capacity: Int
        let members: [Player]
    }
    struct Game: Decodable {
        let mode: String
        let playing: Bool
        let capacity: Int?
        let players: [Player]
    }
    struct Queue: Decodable { let mode: String; let players: Int }
    let rooms: [Room]
    let games: [Game]
    let queues: [Queue]

    var summary: String {
        var lines = rooms.map { room in
            let names = room.members.map(\.username).joined(separator: ", ")
            return "\(room.name)  ·  \(room.members.count)/\(room.capacity)" + (names.isEmpty ? "" : "\n" + names)
        }
        if lines.isEmpty { lines.append("No rooms listed") }
        for queue in queues { lines.append("\(queue.mode)  ·  \(queue.players) searching") }
        for game in games {
            let state = game.playing ? "Playing" : "Lobby"
            let count = String(game.players.count) + (game.capacity.map { "/\($0)" } ?? "")
            lines.append("\(game.mode)  ·  \(state)  ·  \(count)\n" + game.players.map(\.username).joined(separator: ", "))
        }
        return lines.joined(separator: "\n\n")
    }
}

struct ChatPage: Decodable {
    struct Message: Decodable { let id: Int; let from, text: String }
    let messages: [Message]
    let last: Int
}

@MainActor
func showLobby() {
    let panel = NSAlert()
    panel.messageText = "RinkSide lobbies"
    panel.informativeText = "Current rooms, queues and matches"
    panel.addButton(withTitle: "Back")
    let (scroll, text) = communityText(height: 300)
    scroll.frame.size = NSSize(width: 360, height: 300)
    text.string = "Loading…"
    panel.accessoryView = scroll
    let task = Task {
        do {
            let snapshot: LobbySnapshot = try await RinkSideService().get("api/lobbies")
            text.string = snapshot.summary
        } catch { text.string = error.localizedDescription }
    }
    // Run the default loop between modal passes so that URLSession can finish.
    let modal = NSApp.beginModalSession(for: panel.window)
    while NSApp.runModalSession(modal) == .continue {
        RunLoop.current.run(until: Date(timeIntervalSinceNow: 0.05))
    }
    NSApp.endModalSession(modal)
    panel.window.orderOut(nil)
    task.cancel()
}

@MainActor
private func communityText(height: CGFloat) -> (NSScrollView, NSTextView) {
    let scroll = NSTextView.scrollableTextView()
    scroll.borderType = .bezelBorder
    scroll.hasVerticalScroller = true
    let text = scroll.documentView as! NSTextView
    text.isEditable = false
    text.isRichText = false
    text.font = .systemFont(ofSize: 13)
    text.textContainerInset = NSSize(width: 5, height: 7)
    scroll.heightAnchor.constraint(greaterThanOrEqualToConstant: height).isActive = true
    return (scroll, text)
}

// The launcher keeps the account token. Only the game ticket goes to the
// child. The signed-in community chat is separate from Blaze team messages.
@MainActor
final class CommunityWindow: NSObject, NSApplicationDelegate {
    let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 410, height: 560),
                          styleMask: [.titled, .closable, .miniaturizable, .resizable],
                          backing: .buffered, defer: false)
    let service: RinkSideService
    let token: String
    let input = NSTextField()
    let status = NSTextField(labelWithString: "")
    let send = NSButton(title: "Send", target: nil, action: nil)
    private var refresh: Task<Void, Never>?
    private var sending: Task<Void, Never>?
    private var lines = [String]()
    private var cursor = 0

    init(identity: GameIdentity, service: RinkSideService) {
        self.token = identity.token
        self.service = service
        super.init()
        window.title = "RinkSide  ·  " + identity.name
        window.isReleasedWhenClosed = false
        window.minSize = NSSize(width: 360, height: 500)
        let (games, lobby) = communityText(height: 135)
        let (messages, chat) = communityText(height: 155)
        input.placeholderString = "Message the RinkSide community"
        input.target = self
        input.action = #selector(sendLine)
        send.target = self
        send.action = #selector(sendLine)
        let row = NSStackView(views: [input, send])
        row.orientation = .horizontal
        let heading = NSTextField(labelWithString: "Live lobbies")
        let label = NSTextField(labelWithString: "Community chat")
        for h in [heading, label] { h.font = .boldSystemFont(ofSize: 14) }
        status.font = .systemFont(ofSize: 11)
        status.textColor = .secondaryLabelColor
        status.lineBreakMode = .byTruncatingTail
        let stack = NSStackView(views: [heading, games, label, messages, row, status])
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 10
        stack.edgeInsets = NSEdgeInsets(top: 14, left: 14, bottom: 14, right: 14)
        for item in [games, messages, row, status] {
            item.widthAnchor.constraint(equalTo: stack.widthAnchor, constant: -28).isActive = true
        }
        games.heightAnchor.constraint(equalTo: messages.heightAnchor, multiplier: 0.78).isActive = true
        window.contentView = stack
        window.setContentSize(NSSize(width: 410, height: 560))
        window.center()
        window.makeKeyAndOrderFront(nil)
        refresh = Task { [weak self] in
            while !Task.isCancelled {
                if let self, self.window.isVisible && !self.window.isMiniaturized {
                    await self.update(lobby: lobby, chat: chat)
                }
                try? await Task.sleep(for: .seconds(5))
            }
        }
    }

    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows flag: Bool) -> Bool {
        window.makeKeyAndOrderFront(nil)
        return true
    }

    func stop() { refresh?.cancel(); sending?.cancel() }

    private func update(lobby: NSTextView, chat: NSTextView) async {
        do {
            let rooms: LobbySnapshot = try await service.get("api/lobbies")
            if lobby.string != rooms.summary { lobby.string = rooms.summary }
        } catch { lobby.string = "Could not refresh lobbies. " + error.localizedDescription }
        do {
            let page: ChatPage = try await service.get("api/chat", token: token,
                                            query: [.init(name: "after", value: String(cursor))])
            if page.last < cursor { cursor = 0; lines.removeAll(); chat.string = ""; return }
            for m in page.messages where m.id > cursor { lines.append(m.from + "   " + m.text) }
            if !page.messages.isEmpty {
                lines = Array(lines.suffix(100))
                chat.string = lines.joined(separator: "\n")
                chat.scrollToEndOfDocument(nil)
            }
            cursor = page.last
            if status.stringValue.hasPrefix("Chat offline") { status.stringValue = "" }
        } catch { status.stringValue = "Chat offline. " + error.localizedDescription }
    }

    @objc private func sendLine() {
        let body = input.stringValue.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !body.isEmpty, send.isEnabled else { return }
        guard body.unicodeScalars.count <= 96 else { status.stringValue = "Use up to 96 characters."; return }
        send.isEnabled = false
        sending = Task {
            defer { send.isEnabled = true }
            do {
                try await service.postMessage(body, token: token)
                if input.stringValue.trimmingCharacters(in: .whitespacesAndNewlines) == body { input.stringValue = "" }
                status.stringValue = "Sent"
            } catch { status.stringValue = error.localizedDescription }
        }
    }
}
