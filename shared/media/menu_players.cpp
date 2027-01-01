#include "shared/media/menu_players.h"
#include "shared/performance/frame_pacing.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef __APPLE__
#include <cerrno>
#include <csignal>
#include <crt_externs.h>
#include <mach-o/dyld.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#else
#include "shared/media/vp6_bridge.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <rex/logging.h>

namespace nhl::menu_players {
namespace {

using Clock = std::chrono::steady_clock;
using Frame = std::unique_ptr<uint8_t[]>;

// tools/content/menu_players.py: four players, 12 s each at 30 frames a second.
constexpr unsigned kClip = 10252, kPlayers = 4, kSeconds = 12, kFps = 30;
constexpr unsigned kLoop = kPlayers * kSeconds * kFps;
constexpr size_t kQueue = 4;  // also covers the restart at the end of the clip
constexpr auto kFrame = std::chrono::nanoseconds(1000000000 / kFps);
constexpr auto kIdle = std::chrono::seconds(20);

std::mutex g_mutex;
std::condition_variable g_wake;
std::deque<Frame> g_ready;
std::vector<Frame> g_free;
Clock::time_point g_last_draw{};  // none yet: the menu is still loading
std::atomic<bool> g_on{false};
std::atomic<bool> g_covered{false};  // a full screen is open

// The texels are Xbox 360 tiled: 32 x 32 texel tiles of 4 KB. A tile's inside is the same
// everywhere, in runs of four texels.
struct Tile {
  uint16_t at[32][8];
  Tile() {
    for (unsigned y = 0; y < 32; ++y)
      for (unsigned i = 0; i < 8; ++i) {
        const unsigned x = i * 4, micro = ((x & 7) + ((y & 6) << 2)) << 2;
        const unsigned o = ((micro & ~15u) << 1) + (micro & 15) + ((y & 8) << 5) + ((y & 1) << 4);
        at[y][i] = uint16_t(((o & ~511u) << 3) + ((o & 448) << 2) + (o & 63) + ((y & 16) << 7) +
                            (((((y & 8) >> 2) + (x >> 3)) & 3) << 6));
      }
  }
};

void TileFrame(const uint8_t* src, uint8_t* dst) {
  static const Tile tile;
  static_assert(kWidth % 32 == 0 && kHeight % 32 == 0);
  for (unsigned y = 0; y < kHeight; ++y) {
    uint8_t* row = dst + size_t(y / 32) * (kWidth / 32) * 4096;
    const auto& at = tile.at[y % 32];
    for (unsigned tx = 0; tx < kWidth / 32; ++tx, row += 4096)
      for (unsigned i = 0; i < 8; ++i, src += 16) std::memcpy(row + at[i], src, 16);
  }
}

// The clip stores colour above the alpha mask. Both are full range.
std::string Filter() {
  const std::string half = std::to_string(kWidth) + ":" + std::to_string(kHeight);
  return "[0:v]format=yuv420p,split[a][b];[a]crop=" + half + ":0:0[c];[b]crop=" + half + ":0:" +
         std::to_string(kHeight) + ",format=yuv420p,extractplanes=y[m];[c][m]alphamerge,format=abgr";
}

#ifdef __APPLE__
#include "shared/app/macos/menu_decoder.inc"
#else
bool PrepareClip(std::filesystem::path& file) {
  file += ".players.webm";
  const auto module = GetModuleHandleW(nullptr);
  const auto found = FindResourceW(module, MAKEINTRESOURCEW(kClip), MAKEINTRESOURCEW(10));
  if (!found) return false;
  const size_t size = SizeofResource(module, found);
  const auto* data = static_cast<const char*>(LockResource(LoadResource(module, found)));
  if (!data || !size) return false;
  {
    std::ifstream in(file, std::ios::binary);
    std::vector<char> old(size + 1);
    in.read(old.data(), std::streamsize(old.size()));
    if (size_t(in.gcount()) == size && !std::memcmp(old.data(), data, size)) return true;
  }
  auto part = file;
  part += "." + std::to_string(GetCurrentProcessId());
  {
    std::ofstream out(part, std::ios::binary | std::ios::trunc);
    if (!out.write(data, std::streamsize(size)) || !out.flush()) return false;
  }
  std::error_code ec;
  std::filesystem::rename(part, file, ec);
  if (ec) std::filesystem::remove(part, ec);
  return std::filesystem::file_size(file, ec) == size && !ec;
}

struct Decoder {
  HANDLE process = nullptr, pipe = nullptr;

  bool Open(const std::filesystem::path& file, unsigned frame) {
    const std::string args =
        "-v error -threads 2 -ss " + std::to_string(double(frame) / kFps) + " -i \"";
    const std::string graph = "\" -filter_complex \"" + Filter() + "\" -f rawvideo pipe:1";
    return SpawnFfmpeg(std::wstring(args.begin(), args.end()) + file.wstring() +
                           std::wstring(graph.begin(), graph.end()),
                       process, pipe);
  }
  bool Read(uint8_t* to) {
    for (size_t at = 0; at < kBytes;) {
      DWORD got = 0;
      if (!ReadFile(pipe, to + at, DWORD(kBytes - at), &got, nullptr) || !got) return false;
      at += got;
    }
    return true;
  }
  void Close() {
    if (pipe) CloseHandle(pipe);
    if (process) {
      TerminateProcess(process, 0);
      CloseHandle(process);
    }
    process = pipe = nullptr;
  }
};

#endif

// Decodes ahead while the menu is shown. A full queue blocks ffmpeg on its pipe, and it is
// closed once the menu has been away for a while; the queued frames carry the picture on
// when the menu returns.
void Work(std::filesystem::path file, std::stop_token stop) {
  if (!PrepareClip(file)) {
    REXLOG_WARN("[menu-players] clip not available: the still picture stays");
    return;
  }
  const auto raw = std::make_unique<uint8_t[]>(kBytes);
  Decoder decoder;
  unsigned frame = std::random_device{}() % kPlayers * kSeconds * kFps;
  bool delivered = false;
  REXLOG_INFO("[menu-players] starting with player {}", frame / (kSeconds * kFps));
  while (!stop.stop_requested()) {
    Frame out;
    {
      std::unique_lock lock(g_mutex);
      g_wake.wait_for(lock, std::chrono::seconds(1), [] { return g_ready.size() < kQueue; });
      const bool drawn = g_last_draw != Clock::time_point{};
      const bool away = drawn ? Clock::now() - g_last_draw > kIdle : nhl::frame_pacing::InGameplay();
      if (away || g_ready.size() >= kQueue) {
        lock.unlock();
        if (away && decoder.process) {
          decoder.Close();
          REXLOG_INFO("[menu-players] menu left: decoder closed");
        }
        if (away) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        continue;
      }
      if (!g_free.empty()) {
        out = std::move(g_free.back());
        g_free.pop_back();
      }
    }
    if (!out) out = std::make_unique<uint8_t[]>(kBytes);
    if (!decoder.process) {
      delivered = false;
      if (!decoder.Open(file, frame)) {
        REXLOG_WARN("[menu-players] decoder did not start: the still picture stays");
        return;
      }
    }
    if (!decoder.Read(raw.get())) {
      decoder.Close();
      if (!delivered) {
        REXLOG_WARN("[menu-players] the clip did not decode: the last picture stays");
        return;
      }
      continue;
    }
    if (!delivered) REXLOG_INFO("[menu-players] decoding from frame {}", frame);
    delivered = true;
    frame = (frame + 1) % kLoop;
    TileFrame(raw.get(), out.get());
    std::lock_guard lock(g_mutex);
    g_ready.push_back(std::move(out));
  }
}

}  // namespace

void Start(const std::filesystem::path& cache) {
  const char* off = std::getenv("NHL_MENU_PLAYERS");
  if ((off && *off == '0') || g_on.exchange(true)) return;
  static std::jthread worker([cache](std::stop_token stop) {
    try {
      Work(cache, stop);
    } catch (const std::exception& e) {
      REXLOG_WARN("[menu-players] stopped: {}", e.what());
    }
  });
}

void OnMenuTrace(std::string_view text) {
  // "[CafeFE_ScreenManager] changeMainScreen() Screen Stack = game/screens/blank,<screen>,...".
  // The menu itself is the blank screen; goBackScreen() prints the stack it is about to pop.
  constexpr std::string_view kStack = "Screen() Screen Stack =";
  const size_t at = text.find(kStack);
  if (at == text.npos) return;
  auto open = std::count(text.begin() + at + kStack.size(), text.end(), ',');
  if (text.find("goBackScreen()") != text.npos) --open;
  g_covered.store(open > 0, std::memory_order_relaxed);
}

bool Show(uint8_t* texels) {
  static Frame shown;
  static Clock::time_point due{};
  if (!g_on.load(std::memory_order_relaxed)) return false;
  if (g_covered.load(std::memory_order_relaxed)) {
    if (texels[sizeof(kMark) - 1] == kHidden) return false;
    std::memset(texels, 0, kBytes);
    std::memcpy(texels, kMark, sizeof(kMark));
    texels[sizeof(kMark) - 1] = kHidden;
    return true;
  }
  // A menu that was just loaded holds the still picture again: go on from the last frame.
  bool write = texels[sizeof(kMark) - 1] != kPlaying;
  const auto now = Clock::now();
  {
    std::lock_guard lock(g_mutex);
    g_last_draw = now;
    // Half a 120 Hz refresh early counts as on time, so 60 fps shows each frame twice.
    if (now + std::chrono::milliseconds(4) >= due && !g_ready.empty()) {
      Frame old = std::exchange(shown, std::move(g_ready.front()));
      g_ready.pop_front();
      if (old) g_free.push_back(std::move(old));
      due = now - due > 2 * kFrame ? now + kFrame : due + kFrame;
      write = true;
    }
  }
  if (!write || !shown) return false;
  g_wake.notify_one();
  std::memcpy(texels, shown.get(), kBytes);
  std::memcpy(texels, kMark, sizeof(kMark));
  texels[sizeof(kMark) - 1] = kPlaying;
  return true;
}

}  // namespace nhl::menu_players
