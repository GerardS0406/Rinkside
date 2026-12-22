// Online display lag: how far the picture trails the newest simulated frame.
//
// The game draws live play from recorded 30 Hz frames, `lag` frames behind the newest one.
// Online it sets that lag from how unevenly the checker slot's inputs arrive (sub_8313B018,
// every 15 inputs, 0.25-3.5 frames, 8-117 ms) through sub_8313AE00(qm, lag, snap). It is
// display only: nothing the match simulates reads it.
//
// NHL_PROBE=1 logs the share of time spent at each lag every 30 s, next to the probe's press
// times, whose last stage is the first swap after the frame is recorded and so excludes it.
#include <chrono>
#include <cstdint>
#include <map>
#include <string>

#include <fmt/format.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/types.h>

#include "generated/default/nhllegacy_init.h"

namespace nhl::probe {
extern const bool g_on;
}

REX_EXTERN(__imp__sub_8313AE00);

// sub_8313AE00(qm, f1 = lag in 33 ms frames, r5 = snap).
extern "C" REX_FUNC(sub_8313AE00) {
  if (nhl::probe::g_on) {
    using Clock = std::chrono::steady_clock;
    static std::map<int, double> ms_at;  // by quarter frame; sim thread only
    static double lag = 0;
    static Clock::time_point since{}, logged{};
    const auto now = Clock::now();
    if (since != Clock::time_point{}) ms_at[int(lag * 4 + 0.5)] += std::chrono::duration<double, std::milli>(now - since).count();
    else logged = now;
    since = now;
    lag = ctx.f1.f64;
    if (now - logged >= std::chrono::seconds(30)) {
      logged = now;
      double total = 0, sum = 0;
      for (const auto& [q, ms] : ms_at) total += ms, sum += ms * q / 4;
      std::string shares;
      for (const auto& [q, ms] : ms_at) shares += fmt::format(" {:.2f}:{:.0f}%", q / 4.0, 100 * ms / total);
      REXLOG_INFO("[probe] display lag mean {:.2f} frames ({:.0f} ms), period {} ms:{}", sum / total,
                  sum / total * 1000 / 30, REX_LOAD_U32(REX_LOAD_U32(0x83C175CC) + 32), shares);
      ms_at.clear();
    }
  }
  __imp__sub_8313AE00(ctx, base);
}
