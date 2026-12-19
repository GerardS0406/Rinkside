// Read-only check against RinkSide's live service. Compile with the Swift
// launcher sources listed in documentation/macos.md. No account needed.
import Foundation

@main
struct OnlineCheck {
    static func main() async {
        do {
            guard CommandLine.arguments.count == 2 else {
                throw ServiceError("Supply the extracted game directory.")
            }
            let game = URL(fileURLWithPath: CommandLine.arguments[1], isDirectory: true)
            let cache = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
            defer { try? FileManager.default.removeItem(at: cache) }
            let service = RinkSideService()
            let roster = try await service.prepare(game: game, cache: cache)
            let cached = try await service.prepare(game: game, cache: cache)
            guard roster == cached else { throw ServiceError("Roster changed during the check. Retry.") }
            print("Release", rinkSideRelease, "verified and reloaded roster", roster.lastPathComponent)
            let snapshot: LobbySnapshot = try await service.get("api/lobbies")
            print("Rooms", snapshot.rooms.count, "games", snapshot.games.count, "queues", snapshot.queues.count)
            for room in snapshot.rooms { print(room.kind, room.members.count, "of", room.capacity) }
            for game in snapshot.games where game.mode.contains("EASHL") {
                print(game.mode, game.playing ? "in game" : "in lobby", game.players.count)
            }
        } catch {
            FileHandle.standardError.write(Data((error.localizedDescription + "\n").utf8))
            exit(1)
        }
    }
}
