// The same tunnel, session and invite queue as the PC overlay. Run AppKit
// on the SDL main thread, leaving the game and network pumps running.
#import <AppKit/AppKit.h>
#include <SDL3/SDL.h>
#include <atomic>
#include "online/client/social/friends_invites.h"

using namespace nhl::online;

namespace {
std::atomic<bool> open_requested{false};
bool WatchButtons(void*, SDL_Event* event) {
  if (event->type == SDL_EVENT_KEY_DOWN && !event->key.repeat &&
      (event->key.key == SDLK_F1 || (event->key.key == SDLK_I && (event->key.mod & SDL_KMOD_GUI))))
    open_requested = true;
  if (event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
    if (event->gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_STICK) NoteInviteButton();
    if (event->gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_STICK && LeftStickInvites())
      open_requested = true;
  }
  return true;
}
NSString* Text(const std::string& s) {
  return [NSString stringWithUTF8String:s.c_str()] ?: @"RinkSide player";
}
}

@interface RSFriends : NSObject <NSWindowDelegate>
@property(strong) NSPanel* panel;
@property(copy) NSString* snapshot;
@property(copy) NSArray<NSNumber*>* players;
@property(copy) NSString* sender;
@property(copy) NSString* invitation;
@end

@implementation RSFriends
- (void)windowWillClose:(NSNotification*)note {
  if (self.sender) AnswerInvite(false);
  self.snapshot = nil;
  self.sender = nil;
  CloseInvitePicker();
}
- (void)respond:(NSButton*)sender {
  std::string from, what;
  if (PendingInvite(&from, &what) && [self.sender isEqual:Text(from)] &&
      [self.invitation isEqual:Text(what)]) AnswerInvite(sender.tag == 1);
  self.snapshot = nil;
}
- (void)invite:(NSButton*)button {
  if (HasInviteSession() && NSUInteger(button.tag) < self.players.count)
    InviteToGame(self.players[button.tag].unsignedLongLongValue);
}
- (void)refresh:(id)sender {
  CloseInvitePicker();
  OpenInvites();
}
- (NSButton*)button:(NSString*)title action:(SEL)action x:(int)x y:(int)y {
  NSButton* b = [NSButton buttonWithTitle:title target:self action:action];
  b.frame = NSMakeRect(x, y, 126, 32);
  return b;
}
- (void)tick {
  std::string from, what;
  bool league = false;
  const bool incoming = PendingInvite(&from, &what, &league);
  if (!incoming && !InvitePickerOpen()) {
    if (self.snapshot || self.panel.visible) [self.panel orderOut:nil];
    self.snapshot = nil;
    self.sender = nil;
    return;
  }
  std::vector<InviteFriend> friends;
  const bool loaded = !incoming && InvitePickerFriends(&friends);
  const bool session = HasInviteSession();
  NSMutableString* key = [NSMutableString stringWithFormat:@"%d/%d/%d/%d/%@/%@",
      incoming, league, loaded, session, Text(from), Text(what)];
  for (auto& f : friends) [key appendFormat:@"/%llu/%d/%d/%@", (unsigned long long)f.xuid,
                            f.online, f.invite, Text(f.name)];
  if ([self.snapshot isEqual:key]) return;
  const bool show = !self.snapshot || incoming != (self.sender != nil);
  self.snapshot = key;
  self.sender = incoming ? Text(from) : nil;
  self.invitation = Text(what);
  if (!self.panel) {
    self.panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0,0,400,344)
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
        backing:NSBackingStoreBuffered defer:NO];
    self.panel.delegate = self;
    self.panel.releasedWhenClosed = NO;
    self.panel.hidesOnDeactivate = NO;
    self.panel.level = NSFloatingWindowLevel;
    self.panel.collectionBehavior = NSWindowCollectionBehaviorFullScreenAuxiliary |
                                    NSWindowCollectionBehaviorMoveToActiveSpace;
    [self.panel center];
  }
  self.panel.title = incoming ? @"RinkSide • Invitation" : @"RinkSide • Friends";
  const int height = incoming ? 150 : 344;
  [self.panel setContentSize:NSMakeSize(400,height)];
  NSView* content = [[NSView alloc] initWithFrame:NSMakeRect(0,0,400,height)];
  self.panel.contentView = content;
  NSTextField* heading = [NSTextField wrappingLabelWithString:incoming ?
      [NSString stringWithFormat:@"%@ invited you to %@.", Text(from), what.empty() ? @"a game" : Text(what)] :
      !loaded ? @"Getting friends from RinkSide…" : friends.empty() ? @"Add friends in the RinkSide launcher." :
      session ? @"Invite a friend to your game" : @"Create a game session to send invitations."];
  heading.font = [NSFont boldSystemFontOfSize:15];
  heading.frame = NSMakeRect(20, height - (incoming ? 93 : 59), 360, incoming ? 78 : 40);
  [content addSubview:heading];
  if (incoming) {
    if (!league) {
      NSButton* accept = [self button:@"Accept" action:@selector(respond:) x:256 y:14];
      accept.tag = 1;
      [content addSubview:accept];
    }
    [content addSubview:[self button:league ? @"Dismiss" : @"Decline" action:@selector(respond:) x:14 y:14]];
    if (show) [NSApp requestUserAttention:NSInformationalRequest];
  } else {
    NSScrollView* scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(12,56,376,226)];
    scroll.hasVerticalScroller = YES;
    scroll.drawsBackground = NO;
    int h = std::max(226, int(friends.size()) * 36);
    NSView* rows = [[NSView alloc] initWithFrame:NSMakeRect(0,0,356,h)];
    NSMutableArray* players = [NSMutableArray array];
    for (auto& f : friends) {
      int y = h - 36 * (int(players.count) + 1);
      NSTextField* label = [NSTextField labelWithString:Text(f.name)];
      label.frame = NSMakeRect(8,y+8,206,20);
      [rows addSubview:label];
      NSString* status = !f.online ? @"Offline" : f.invite == 1 ? @"Sending…" :
        f.invite == 2 ? @"Delivered" : f.invite == 3 ? @"Unavailable" :
        f.invite == 4 ? @"Retry" : session ? @"Invite" : @"Online";
      NSButton* b = [self button:status action:@selector(invite:) x:224 y:y+2];
      b.enabled = session && f.online && f.invite != 1 && f.invite != 2;
      b.tag = players.count;
      [players addObject:@(f.xuid)];
      [rows addSubview:b];
    }
    self.players = players;
    scroll.documentView = rows;
    [rows scrollPoint:NSMakePoint(0,h-226)];
    [content addSubview:scroll];
    [content addSubview:[self button:@"Refresh" action:@selector(refresh:) x:14 y:12]];
    [content addSubview:[NSButton buttonWithTitle:@"Done" target:self.panel action:@selector(performClose:)]];
    content.subviews.lastObject.frame = NSMakeRect(256,12,126,32);
  }
  if (show) [self.panel makeKeyAndOrderFront:nil];
}
@end

void UpdateMacInvites() {
  static RSFriends* ui = nil;
  static Uint64 next = 0;
  if (SDL_GetTicks() < next) return;
  next = SDL_GetTicks() + 100;
  @autoreleasepool {
    if (!ui) {
      ui = [RSFriends new];
      SDL_AddEventWatch(WatchButtons, nullptr);
    }
    if (open_requested.exchange(false)) OpenInvites();
    [ui tick];
  }
}
