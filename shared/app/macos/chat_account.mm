// Community HTTP calls stay in the Swift helper. The game has no account token.
#import <Foundation/Foundation.h>
#include <sys/socket.h>
#include <unistd.h>
#include <mutex>
#include "online/client/profile/account.h"
#include "online/client/social/chat.h"

namespace nhl::account {
bool Available() {
  static const bool enabled = std::getenv("RINKSIDE_CHAT_SOCKET") && !std::getenv("NHL_VPAD_STDIN");
  return enabled;
}

std::string Username() {
  const char* name = std::getenv("NHL_PROFILE_NAME");
  return name ? name : "";
}

namespace {
// Only called by worker threads. A single request is in flight at a time.
// A broken frame closes the stream so a late reply never enters another room.
NSDictionary* Request(NSDictionary* request) {
  static std::mutex lock;
  std::lock_guard guard(lock);
  if (!Available()) return nil;
  NSMutableData* data = [[NSJSONSerialization dataWithJSONObject:request options:0 error:nil] mutableCopy];
  [data appendBytes:"\n" length:1];
  const int fd = STDIN_FILENO;
  auto fail = [fd]() -> NSDictionary* { shutdown(fd, SHUT_RDWR); return nil; };
  timeval timeout{35, 0};
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
  for (size_t offset = 0; offset < data.length;) {
    ssize_t n = send(fd, (const char*)data.bytes + offset, data.length - offset, 0);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return fail();
    offset += n;
  }
  data.length = 0;
  while (data.length < 1024 * 1024) {
    char buffer[8192];
    ssize_t n = recv(fd, buffer, sizeof(buffer), 0);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return fail();
    [data appendBytes:buffer length:n];
    if (buffer[n - 1] == '\n') {
      id json = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
      return [json isKindOfClass:NSDictionary.class] ? json : fail();
    }
  }
  return fail();
}
}

std::optional<ChatPage> FetchGlobalChat(uint64_t after, uint64_t game) {
  @autoreleasepool {
    NSDictionary* response = Request(@{@"after": @(after), @"game": @(game)});
    if (!response[@"messages"] || !response[@"last"]) return {};
    ChatPage page;
    page.last = [response[@"last"] unsignedLongLongValue];
    for (NSDictionary* m in response[@"messages"])
      page.lines.push_back({[m[@"id"] unsignedLongLongValue], [m[@"from"] UTF8String], [m[@"text"] UTF8String]});
    return page;
  }
}

std::string SendGlobalChat(const std::string& text, uint64_t game) {
  @autoreleasepool {
    NSDictionary* response = Request(@{@"text": @(text.c_str()), @"game": @(game)});
    if (!response) return "Chat connection lost";
    return response[@"error"] ? [response[@"error"] UTF8String] : "";
  }
}

bool PostLiveScore(const std::string& json) {
  // A signed-in user can still play offline. Only report a joined match.
  if (!nhl::chat::GameId()) return false;
  @autoreleasepool {
    NSData* data = [NSData dataWithBytes:json.data() length:json.size()];
    id board = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
    if (![board isKindOfClass:NSDictionary.class]) return false;
    NSDictionary* response = Request(@{@"live": board, @"game": @0});
    return response && !response[@"error"];
  }
}

std::string LobbySummary() {
  @autoreleasepool {
    NSDictionary* response = Request(@{@"lobbies": @YES, @"game": @0});
    return response[@"summary"] ? [response[@"summary"] UTF8String] : "Lobbies unavailable";
  }
}
}  // namespace nhl::account
