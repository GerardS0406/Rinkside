// Included by nhl_vk_backend.cpp after the SDK headers.
#include "online/client/match/scorer_banner.h"

namespace nhl::graphics {

struct NhlVkCommandProcessor::Officials {
  using Point = officials::Point;
  using Scene = officials::Scene;
  using Texture = rex::graphics::xenos::xe_gpu_texture_fetch_t;
  using Memory = rex::memory::Memory;
  static constexpr unsigned kFetch = 0x4800, kRow = 0x4000 + 248 * 4;
  static constexpr unsigned kRowBytes = 384 * 16, kPoseBytes = 3 * kRowBytes;
  static constexpr unsigned kPaletteBytes = 32 * kRowBytes, kJerseyBytes = 172032;
  // Rows 120..122 are the official's body, head and equipment. Distinguish
  // materials by shader and atlas size, as mesh index counts vary by LOD.
  static constexpr unsigned kWidths[] = {512, 1024, 1024, 128};
  static constexpr uint64_t kBodyShader = 0xc7e8417a32b7309bULL;

  // The game culls individual parts, even when another official is in view.
  // Retain the match's static indexed mesh bindings, never its camera or
  // targets.
  struct Part {
    rex::graphics::Shader *vs = nullptr, *ps = nullptr;
    IndexBufferInfo indices{};
    uint32_t fetch[192], skin[32];
    rex::graphics::xenos::PrimitiveType primitive{};
    int row;
    uint32_t dma[3], flags[40], vsdata[232 * 4], psdata[256 * 4], raster[3];
    uint32_t vertex[4], program[3];
  } parts[9]{}, detail[16]{};
  struct Pose {
    uint32_t data[kPoseBytes / 4];
  };
  officials::Crew crew;
  uint64_t boxed = 0;
  uint32_t allocation = 0, page = 0, source = 0;
  uint32_t match = 0;
  uint64_t frame = ~0ull;
  unsigned previous = 0, visible = 0;
  bool active = false, detailed = false, rink_pass = false;
  Texture palette{};
  Memory* memory = nullptr;

  ~Officials() {
    if (allocation) memory->SystemHeapFree(allocation);
  }

  void clear() {
    for (auto& part : parts) part.vs = nullptr;
    for (auto& part : detail) part.vs = nullptr;
    source = previous = visible = 0;
    palette = {};
    rink_pass = false;
    newest = 0;
    std::fill(history.begin(), history.end(), Sample{});
    crew = {};
    boxed = 0;
    sampled = play_key = pending_seek = 0;
    playback = false;
    for (auto& row : recorded) row.key = 0;
    run.clear();
    for (auto& cycle : cycles) cycle.clear();
    active = false;
  }

  // Render and simulation run on different threads. An object may have
  // disappeared since its pointer was read. Never dereference a stale body.
  bool read(uint32_t a, void* dst, size_t bytes) const {
    return a >= 0x10000 && a < 0xFFFF0000 &&
           ReadProcessMemory(GetCurrentProcess(), memory->TranslateVirtual(a), dst, bytes, nullptr);
  }
  uint32_t word(uint32_t a) const {
    uint32_t value;
    return read(a, &value, 4) ? _byteswap_ulong(value) : 0;
  }
  static float number(uint32_t v) { return std::bit_cast<float>(_byteswap_ulong(v)); }

  bool position(uint32_t object, Point& p, bool puck = false, Point* ahead = nullptr) const {
    uint32_t body[23];
    if (!object || !read(word(object + 32), body, sizeof(body)) ||
        _byteswap_ulong(body[0]) != (puck ? 0x8229746Cu : 0x822974A0u))
      return false;
    p = {number(body[12]), number(body[14])};
    if (ahead) {
      const Point v{number(body[20]), number(body[22])};
      *ahead = p + (v * 8.f).limit(4.f);
    }
    return std::abs(p.x) < 16 && std::abs(p.z) < 34;
  }

  bool scene(Scene& s) {
    s.phase = word(0x83C1D220);
    s.goals = scorer_banner::GoalSequence();
    s.seconds = word(0x83C876B0) & 65535;
    // The online test rig can shorten the game clock itself (period_length.cpp).
    // Keep the first regulation drop with a referee even in a shortened match.
    static const int cap = [] {
      const char* value = std::getenv("NHL_TEST_PERIOD_SECONDS");
      return value ? std::atoi(value) : 0;
    }();
    if (cap > 0 && cap < 1200) s.regulation_seconds = cap;
    s.period = word(0x83C876B8);
    if ((s.phase < 3 || s.phase > 7) || s.period > 20 || !position(word(0x83C1D274), s.puck, true, &s.ahead))
      return false;
    // A cutaway can retire the native actor while the play continues.
    // Only the release needs its coordinates.
    if (!position(word(0x83C1D3B8), s.native)) {
      if (s.phase == 3) return false;
      s.native = crew.skaters[crew.dropper].pos;
    }
    // 834877D8 updates the two puck-in-zone latches and the per-team
    // offside flags. Team +196 (834020C8) changes sign when ends switch.
    // A disabled ruleset leaves the zone latches stale.
    uint8_t entered[2]{}, warning[2]{}, pending = 0;
    const uint32_t rules = word(0x83C1D218);
    const bool enabled =
        rules && word(rules + 12) != 0 && read(0x83C952C8, entered, 2) && read(0x83C85EE0 + 112, warning, 2);
    s.penalty = read(skaters::kPenaltyBox + 2168, &pending, 1) && pending > 0 && pending <= 10;
    // An immediate call can skip the pending byte between two frames.
    // Read the box once per recorded tick, including coincidental minors.
    if (s.tick != newest) {
      uint8_t entries[40][48];
      if (read(skaters::Penalty(0, 0), entries, sizeof(entries))) {
        uint64_t current = 0;
        for (unsigned i = 0; i < 40; i++)
          if (entries[i][2]) current |= uint64_t{1} << i;
        s.boxed = (current & ~boxed) != 0;
        boxed = current;
      }
    }
    for (unsigned team = 0; team < 2; ++team) {
      const uint32_t club = word(0x83C1D26C + team * 4);
      if (!club) continue;
      const float direction = std::bit_cast<float>(word(club + 196));
      if (enabled && std::abs(direction) == 1.f)
        s.zones[direction > 0 ? 1 : 0] = {entered[team] == 1, warning[team] == 1};
      uint32_t slots[7];
      if (!read(club + 424, slots, sizeof(slots))) continue;
      for (unsigned slot = 0; slot < std::size(slots); ++slot) {
        auto& t = s.traffic[s.count];
        t.goalie = slot == 0;
        t.team = team;
        if (position(_byteswap_ulong(slots[slot]), t.pos, false, &t.ahead)) ++s.count;
      }
    }
    return true;
  }

  bool allocate() {
    if (allocation) return true;
    allocation =
        memory->SystemHeapAlloc(kPaletteBytes + kJerseyBytes, 4096, rex::memory::kSystemHeapPhysical);
    if (!allocation) return false;
    page = memory->GetPhysicalAddress(allocation) >> 12;
    return true;
  }

  // Use the league's actual BC1 jersey. At the three gameplay mip levels,
  // continue the vertical stripes over the bands and darken the folded seams.
  // Only this private texture is edited. Keep the crest and chest untouched.
  bool uniform(Texture t) {
    if (source && source == t.base_address) return true;
    if (!t.tiled || t.format != rex::graphics::xenos::TextureFormat::k_DXT1 || t.size_2d.width != 1023 ||
        t.size_2d.height != 1023 || !t.mip_address || t.mip_max_level < 3)
      return false;
    if (!allocate()) return false;
    auto* target = memory->TranslateVirtual<uint8_t*>(allocation) + kPaletteBytes;
    // Stage through ordinary memory. Reusing the private texture in a
    // second matchup must notify the SDK's page write tracking.
    std::vector<uint8_t> pixels(kJerseyBytes);
    auto* original = pixels.data();
    if (!ReadProcessMemory(GetCurrentProcess(), memory->TranslatePhysical(t.mip_address << 12), original,
                           kJerseyBytes, nullptr))
      return false;
    std::memcpy(target, original, kJerseyBytes);
    for (int width : {128, 64, 32}) {
      auto block = [&](int x, int y) {
        return rex::graphics::texture_util::GetTiledOffset2D(x, y, width, 3);
      };
      for (int y = 0; y < width; ++y) {
        for (int x = 0; x < width; ++x) {
          const int u = std::min(x, width - 1 - x) * 1024 / width;
          const int v = y * 1024 / width;
          if (u < 252 && v >= 160 && v <= 304) {
            std::memcpy(target + block(x, y), original + block(x, width * 5 / 16), 8);
          } else if (u < 216 && v >= 600) {
            std::memcpy(target + block(x, y), original + block(width / 4, width / 3), 8);
          }
        }
      }
      target += width * width * 8;
      original += width * width * 8;
    }
    source = t.base_address;
    return true;
  }

  Texture stripes(Texture t) const {
    t.base_address = page + kPaletteBytes / 4096;
    t.mip_address = t.base_address + 32;
    t.size_2d.width = t.size_2d.height = 511;
    t.pitch = 16;
    t.mip_max_level = 2;
    return t;
  }

  // Rigid bind-to-ice transforms. Adjacent bones share the same pivot,
  // including the separate hand and finger meshes in the other skin rows.
  struct Vec {
    float x, y, z;
    Vec operator+(Vec b) const { return {x + b.x, y + b.y, z + b.z}; }
    Vec operator-(Vec b) const { return {x - b.x, y - b.y, z - b.z}; }
    Vec operator*(float k) const { return {x * k, y * k, z * k}; }
    float dot(Vec b) const { return x * b.x + y * b.y + z * b.z; }
    Vec cross(Vec b) const { return {y * b.z - z * b.y, z * b.x - x * b.z, x * b.y - y * b.x}; }
    Vec unit() const { return *this * (1.f / std::sqrt(std::max(.000001f, dot(*this)))); }
  };

  struct Joint {
    Vec x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}, offset{};
    Vec rotate(Vec v) const { return x * v.x + y * v.y + z * v.z; }
    Vec apply(Vec v) const { return offset + rotate(v); }
    Joint blend(const Joint& b, float t) const {
      auto mix = [&](Vec a, Vec v) { return a + (v - a) * t; };
      return {mix(x, b.x), mix(y, b.y), mix(z, b.z), mix(offset, b.offset)};
    }
    // Keep the longitudinal and transverse axes orthogonal while blending
    // a sampled stride into a signal. No scale or shear goes into the limb.
    Joint rotation_toward(const Joint& other, float amount) const {
      const Vec forward = (z + (other.z - z) * amount).unit();
      const Vec right = (y + (other.y - y) * amount).cross(forward).unit();
      return {right, forward.cross(right), forward};
    }
    Joint anchor(Vec bind, Vec point) const { return {x, y, z, point - rotate(bind)}; }
    Joint then(const Joint& outer) const {
      return {outer.rotate(x), outer.rotate(y), outer.rotate(z), outer.apply(offset)};
    }
    static Joint pitch(float angle) {
      const float c = std::cos(angle), s = std::sin(angle);
      return {{1, 0, 0}, {0, c, s}, {0, -s, c}};
    }
    static Joint roll(float angle) {
      const float c = std::cos(angle), s = std::sin(angle);
      return {{c, s, 0}, {-s, c, 0}, {0, 0, 1}};
    }
    static Joint yaw(float angle) {
      const float c = std::cos(angle), s = std::sin(angle);
      return {{c, 0, -s}, {0, 1, 0}, {s, 0, c}};
    }
    static Joint twist(Vec axis, float angle) {
      axis = axis.unit();
      const float c = std::cos(angle), s = std::sin(angle);
      auto turn = [&](Vec v) { return v * c + axis.cross(v) * s + axis * (axis.dot(v) * (1 - c)); };
      return {turn({1, 0, 0}), turn({0, 1, 0}), turn({0, 0, 1})};
    }
    static Joint aim(Vec from, Vec to) {
      const Vec a = from.unit(), b = to.unit(), axis = a.cross(b);
      const float k = 1.f / std::max(.0001f, 1.f + a.dot(b));
      auto turn = [&](Vec v) { return v + axis.cross(v) + axis.cross(axis.cross(v)) * k; };
      return {turn({1, 0, 0}), turn({0, 1, 0}), turn({0, 0, 1})};
    }
  };

  static uint32_t encode(float f) { return _byteswap_ulong(std::bit_cast<uint32_t>(f)); }

  // Capture the game's own official in motion. Keep poses in rink metres
  // relative to his pelvis and heading, so each official can skate a
  // different route. All samples stay in memory for this match only.
  struct Step {
    Joint bones[128];
    Vec foot(int leg) const { return bones[leg].apply({leg == 112 ? .126f : -.126f, .175f, -.033f}); }
  };

  // One source pose per tick, shared by the four officials. The native
  // skin texture can be stale or absent when the replay camera pans away.
  // Keep just the most recent 34 seconds (6 MiB), then use the stride loops.
  struct RecordedStep {
    uint32_t key = 0;
    Step step;
  };
  std::vector<RecordedStep> recorded = std::vector<RecordedStep>(1024);
  uint32_t play_key = 0;
  float play_fraction = 0;

  bool recorded_step(Step& out) const {
    if (!play_key) return false;
    const auto& a = recorded[play_key % recorded.size()];
    const auto& b = recorded[(play_key + 1) % recorded.size()];
    if (a.key != play_key) return false;
    if (play_fraction == 0 || b.key != play_key + 1)
      out = a.step;
    else
      for (int n = 0; n < 128; ++n) out.bones[n] = a.step.bones[n].blend(b.step.bones[n], play_fraction);
    return true;
  }

  std::vector<Step> run, cycles[2];
  Point previous_hip{};
  uint32_t sampled = 0;
  int direction = 0;

  // Compare both ankles and hands across a four-frame overlap. Only
  // loop a full stride with a matching recovery, never a turn or stop.
  void finish_run() {
    constexpr int overlap = 4;
    float best = .8f;
    int start = 0, length = 0;
    for (int n = 14; n <= 30; ++n) {
      for (int j = 0; j + n + overlap <= int(run.size()); ++j) {
        float error = 0;
        for (int k = 0; k < overlap; ++k) {
          const auto& a = run[j + k];
          const auto& b = run[j + n + k];
          auto sq = [](Vec d) { return d.dot(d); };
          for (int leg : {112, 118}) error += sq(a.foot(leg) - b.foot(leg));
          for (int arm : {54, 85}) {
            const Vec wrist{arm == 54 ? .484f : -.484f, 1.332f, .282f};
            error += .23f * sq(a.bones[arm].apply(wrist) - b.bones[arm].apply(wrist));
          }
        }
        if (error < best) {
          best = error;
          start = j;
          length = n;
        }
      }
    }
    if (length) {
      auto& cycle = cycles[direction];
      cycle.assign(run.begin() + start, run.begin() + start + length);
      for (int k = 0; k < overlap; ++k) {
        for (int i = 0; i < 128; i++) {
          auto& joint = cycle[k].bones[i];
          joint = run[start + length + k].bones[i].blend(joint, float(k) / (overlap - 1));
        }
      }
      if (std::getenv("NHL_OFFICIALS_TRACE"))
        REXLOG_INFO("[officials-stride] backwards={} frames={} match={:.3f}", direction, length, best);
    }
    run.clear();
  }

  bool sample(const Pose& native, Step& stock) {
    auto bone = [&](unsigned n) {
      auto* m = native.data + 12 * n;
      auto column = [&](int j) { return Vec{number(m[j]), number(m[4 + j]), number(m[8 + j])}; };
      return Joint{column(0), column(1), column(2), column(3)};
    };
    const Joint pelvis = bone(0);
    const Vec root = pelvis.apply({0, 1.094f, 0});
    const Point hip{root.x, root.z};
    const Point v = (hip - previous_hip) * 30.f;
    const float forward = v.dot({pelvis.z.x, pelvis.z.z});
    const int backwards = forward < 0;
    const bool skating = root.y > .74f && root.y < 1.01f && std::abs(forward) > 2.f && v.length() < 11.f &&
                         bone(54).apply({.484f, 1.332f, .282f}).y < 1.3f &&
                         bone(85).apply({-.484f, 1.332f, .282f}).y < 1.3f;
    if (!(root.y > .72f && root.y < 1.15f)) return false;
    const auto local = Joint::yaw(-std::atan2(pelvis.z.x, pelvis.z.z)).anchor({hip.x, 0, hip.z}, {});
    for (int i = 0; i < 128; i++) stock.bones[i] = bone(i).then(local);
    if (!playback && sampled != newest) {
      recorded[newest % recorded.size()] = {newest, stock};
      previous_hip = hip;
      // Use the live native animation when the direction and pace fit.
      // Save its blend with the formation so replay follows the same cue.
      for (int i = 0; i < 4; ++i) {
        auto& skater = crew.skaters[i];
        const float pace = skater.velocity.dot({std::sin(skater.heading), std::cos(skater.heading)});
        const bool matches = skating && pace * forward > 0 && std::abs(pace - forward) < 2.6f;
        skater.native += std::clamp(float(matches) - skater.native, -.15f, .15f);
        history[newest % kHistory].formation.skaters[i].native = skater.native;
      }
      if (!skating || sampled + 1 != newest || backwards != direction || run.size() >= 34) finish_run();
      sampled = newest;
      direction = backwards;
      if (skating && cycles[direction].empty()) run.push_back(stock);
    }
    return true;
  }

  // Pose in the official's own skating frame. The phase comes from distance
  // travelled, so a replay pause, reversal or slow motion also drives the feet.
  void skate(unsigned i, uint32_t* data, const Step* stock) const {
    const auto& p = display.skaters[i];
    const float speed = p.velocity.length();
    const float drive = p.drive;
    const float phase = p.stride + i * 4.f;
    // Sit facing into the rink, including on the curved corner glass.
    // The contact point is the hip above the dasher, never the blades.
    const float tuck = p.perch;
    const float side_wall = p.pos.x < 0 ? 1.f : -1.f;
    const float corner = std::clamp(p.pos.z, -21.95f, 21.95f) - p.pos.z;
    const float inward = std::atan2(side_wall * (std::abs(p.pos.x) - 4.42f), corner);
    const Joint facing = Joint::yaw(p.heading + std::remainder(inward - p.heading, 6.2831853f) * tuck);
    const Vec travel{p.velocity.x, 0, p.velocity.z};
    const float forward = travel.dot(facing.z) / std::max(1.f, speed);
    const Joint world = facing.anchor({}, Vec{p.pos.x, 0, p.pos.z} - facing.z * (.43f * tuck));
    // Retain the game's stride timing, blade rotations and joint motion.
    // Native motion plays at 30 samples/sec with a separate playhead per
    // official. Slow the playhead for a glide and blend only at the stop.
    const int dir = forward < 0;
    const auto& cycle = cycles[dir];
    const float time = std::fmod(phase, float(std::max<size_t>(1, cycle.size())));
    const size_t frame_a = size_t(time);
    const Vec pelvis{0, 1.094f, 0};
    const float standing = 1.035f - .09f * drive;
    const Vec centre{0, standing + (1.225f - standing) * tuck + .32f * tuck * (1.f - tuck), 0};
    // A referee raising his arm still pushes and glides. Keep the entire
    // lower chain native. Carry the signal with the moving pelvis so the
    // shirt and trousers meet throughout the blend.
    const float signal = i < 2 ? p.raised : 0.f;
    const float weight =
        (stock || !cycle.empty())
            ? std::min(1.f, drive * 4.f) * (1.f - std::max({i < 2 ? 0.f : p.raised, p.wave, p.point, tuck}))
            : 0.f;
    auto motion = [&](int n) {
      if (cycle.empty()) return stock->bones[n];
      const auto& a = cycle[frame_a].bones[n];
      const auto& b = cycle[(frame_a + 1) % cycle.size()].bones[n];
      Joint moving = a.blend(b, time - float(frame_a));
      if (stock && p.native > 0) moving = moving.blend(stock->bones[n], p.native);
      return moving;
    };
    Vec transfer{};
    if (signal > 0 && weight > 0) transfer = (motion(0).apply(pelvis) - centre) * (weight * signal);
    auto pose = [&](int first, int last, const Joint& local, bool articulated = false) {
      for (int n = first; n <= last; ++n) {
        const bool upper = n >= 1 && n < 110;
        const float blend = articulated ? 0.f : upper ? weight * (1.f - signal) : weight;
        Joint transform = blend > 0 ? local.blend(motion(n), blend) : local;
        if (upper) transform.offset = transform.offset + transfer;
        const Joint m = transform.then(world);
        const uint32_t encoded[12] = {encode(m.x.x), encode(m.y.x), encode(m.z.x), encode(m.offset.x),
                                      encode(m.x.y), encode(m.y.y), encode(m.z.y), encode(m.offset.y),
                                      encode(m.x.z), encode(m.y.z), encode(m.z.z), encode(m.offset.z)};
        std::memcpy(data + n * 12, encoded, sizeof(encoded));
      }
    };
    const Joint hips = Joint{}.anchor(pelvis, centre);
    const Joint torso = Joint::pitch(.17f + .16f * drive - .10f * tuck).anchor(pelvis, centre);
    const Vec neck{0, 1.678f, -.029f};
    const Joint head = Joint::pitch(.055f).then(Joint::yaw(p.look)).anchor(neck, torso.apply(neck));
    pose(0, 0, hips);
    pose(1, 4, torso);
    pose(5, 47, head);

    for (int half = 0; half < 2; ++half) {
      const float side = half ? -1.f : 1.f;
      const int arm = 49 + half * 31;
      const Vec shoulder{side * .207f, 1.555f, -.031f};
      const Vec elbow{side * .404f, 1.396f, .039f};
      const Vec wrist{side * .484f, 1.332f, .282f};
      const float high = half ? 0.f : p.raised;
      const float point = half ? 0.f : p.point;
      const float gesture = std::min(1.f, p.wave + high + point);
      // Raise in front of the shoulder before extending overhead. Swing
      // out as well as forward so the sleeve never flips against the chest.
      const float bend_elbow = half ? 0.f : p.windup;
      const float brace = tuck * (1.f - gesture);
      const float lift = .04f * high + 1.14f * point + .54f * bend_elbow - .34f * brace;
      const float arm_angle = .14f + 2.86f * high + 1.43f * p.wave - .14f * point + .15f * brace;
      Joint shoulder_turn = Joint::roll(side * arm_angle).then(Joint::pitch(-lift));
      if (high > 0) shoulder_turn = Joint::pitch(-2.9f * high * (1.f - high)).then(shoulder_turn);
      const Joint rest = Joint::roll(-side * .892f).then(Joint::pitch(.27f));
      Joint upper = rest.then(Joint::pitch(.08f - .16f * gesture)).then(shoulder_turn);
      // Fingers run along +Z in the bind pose. Both thumbs face forward
      // at rest, palms inward. The forearm straightens as the arm rises.
      const Joint grip{{0, 0, -side}, {side, 0, 0}, {0, -1, 0}};
      // Lead with the elbow. The forearm rises past it before snapping
      // down in line with the upper arm. Keep the thumb on top throughout.
      const float flex = .35f - .27f * gesture + .58f * drive * (1.f - gesture) + 1.38f * bend_elbow;
      const Joint forearm = grip.then(Joint::pitch(-flex)).then(shoulder_turn);
      // The sleeve and hand have different bind rotations. Keep the
      // forearm stripes aligned with the band and the raised palm inward.
      const Joint turn = Joint::roll(1.12f * point + 3.79f * high);
      const Joint cuff = Joint::roll(.78f * point + 4.51f * high);
      Joint lower = Joint::aim(wrist - elbow, {0, 0, 1}).then(cuff).then(forearm);
      Joint hand = turn.then(forearm).then(Joint::pitch(-.25f * point));
      // Elevate the clavicle at the sternum and externally rotate the
      // humerus as the arm rises. Pitch alone folds the sleeve onto the chest.
      Joint collar = torso;
      if (high > 0) {
        const Vec sternum{.022f, 1.610f, .050f};
        collar = Joint::roll(.30f * high).anchor(sternum, sternum).then(torso);
        upper = Joint::twist(elbow - shoulder, 2.60f * high).then(upper);
      }
      const bool articulated = point > 0 || high > 0;
      Vec pivot = collar.apply(shoulder);
      if (articulated && weight > 0) {
        // Interpolate orientations, never the two endpoint positions.
        // Finish leaving the stride before the forearm swings past vertical.
        const float blend = weight * (1.f - signal);
        const float follow = blend * std::max(0.f, 1.f - point * 2.f);
        pivot = pivot + (motion(arm).apply(shoulder) - pivot) * blend;
        upper = upper.rotation_toward(motion(arm), follow);
        lower = lower.rotation_toward(motion(arm + 2), follow);
        hand = hand.rotation_toward(motion(arm + 5), follow);
      }
      upper = upper.anchor(shoulder, pivot);
      lower = lower.anchor(elbow, upper.apply(elbow));
      hand = hand.anchor(wrist, lower.apply(wrist));
      pose(arm - 1, arm - 1, collar);
      // The skin has roll helpers along each sleeve. The elbow follows
      // the hinge alone, then the cuff turns progressively with the hand.
      const Vec humerus = elbow - shoulder, radius = wrist - elbow;
      Joint cap = collar.then(Joint::aim(collar.rotate(humerus), upper.rotate(humerus)));
      // Carry the inner mesh panel toward the head without rolling the
      // palm with it. Share the rotation with the shoulder seam.
      if (high > 0) cap = Joint::twist(humerus, 1.65f * high).then(cap);
      const Joint hinge = upper.then(Joint::aim(upper.rotate(radius), lower.rotate(radius)));
      // Both rotations agree on the elbow-to-wrist axis. Halve the
      // roll in the perpendicular plane to keep the entire seam on axis.
      const Vec seam = radius.cross({0, 1, 0});
      const Vec start = hinge.rotate(seam), end = lower.rotate(seam);
      const Joint middle = hinge.then(Joint::aim(start, start + end));
      pose(arm, arm, upper, articulated);
      pose(arm + 1, arm + 1, cap.anchor(shoulder, pivot), articulated);
      pose(arm + 2, arm + 2, lower, articulated);
      pose(arm + 3, arm + 3, hinge.anchor(elbow, upper.apply(elbow)), articulated);
      pose(arm + 4, arm + 4, middle.anchor(elbow, upper.apply(elbow)), articulated);
      pose(arm + 5, arm + 29, hand, articulated);

      // Stable planted stance for stops, signals and a tuck at the wall.
      // In motion the native ankle and blade matrices pass through intact.
      const int leg = 110 + half * 6;
      const Vec hip{side * .115f, 1.089f, .014f};
      const Vec knee{side * .118f, .629f, .038f};
      const Vec ankle{side * .126f, .175f, -.033f};
      const Vec origin = hips.apply(hip);
      // Knees over the ice, shins hanging down from horizontal thighs.
      const Vec blade{side * (.222f - .045f * tuck), .175f + .565f * tuck, -.03f + .465f * tuck};
      const float dy = blade.y - origin.y;
      const Point reach2 = Point{blade.x - origin.x, blade.z - origin.z}.limit(
          std::sqrt(std::max(0.f, .915f * .915f - dy * dy)));
      const Vec delta{reach2.x, dy, reach2.z};
      const float length = std::sqrt(delta.dot(delta));
      const Vec axis = delta.unit();
      const Vec pole{side * (.1f + .36f * drive), 0, 1};
      const Vec bend = (pole - axis * pole.dot(axis)).unit();
      constexpr float thigh = .4606f, shin = .4596f;
      const float along = .5f * (length + (thigh * thigh - shin * shin) / length);
      const Vec mid = origin + axis * along + bend * std::sqrt(std::max(0.f, thigh * thigh - along * along));
      const Joint femur = Joint::aim(knee - hip, mid - origin).anchor(hip, origin);
      const Joint calf = Joint::aim(ankle - knee, origin + delta - mid).anchor(knee, femur.apply(knee));
      const Joint skate = Joint::yaw(side * .08f).anchor(ankle, calf.apply(ankle));
      pose(leg, leg, femur);
      pose(leg + 1, leg + 1, calf);
      pose(leg + 2, leg + 4, skate);
      pose(leg + 5, leg + 5, femur);
    }
    pose(122, 127, hips);
    std::memcpy(data + 128 * 12, data, kRowBytes);
    std::memcpy(data + 256 * 12, data, kRowBytes);
  }

  void place(unsigned i, const Pose& native, const Step* stock = nullptr) {
    auto* data = memory->TranslateVirtual<uint32_t*>(allocation + i * kPoseBytes);
    if (!display.at_dot || i != display.dropper) {
      skate(i, data, stock);
      return;
    }
    // Rotate the complete native release animation about the centre dot.
    // The palette is in guest byte order, unlike the puck's float registers.
    for (int j = 0; j < 384 * 12; ++j)
      data[j] = j % 12 / 4 == 1 ? native.data[j] : encode(-number(native.data[j]));
  }

  // Record formations with the game's replay keys. In instant replay the
  // playhead is clip-relative, but the decoded A/B bucket entries retain
  // absolute frame numbers (ReplayHeap seek, 0x82D62500).
  struct Sample {
    uint32_t key = 0;
    officials::Formation formation;
  };
  static constexpr unsigned kHistory = 4096;
  std::vector<Sample> history = std::vector<Sample>(kHistory);
  officials::Formation display;
  uint32_t newest = 0;
  bool playback = false;

  uint32_t pending_seek = 0;

  bool timeline(Scene& s) {
    const uint32_t module = word(0x83C31E9C);
    if (!module) return false;
    const uint32_t key = word(module + 0x43D8);
    if (!key) return false;
    // Read t and the two bucket/index pairs together. ReplayHeap walks
    // intermediate buckets even on a paused frame. During that walk A
    // can point to a different play and B to the end of the recording.
    uint32_t cursor[16]{};
    if (!read(0x83BE3778, cursor, sizeof(cursor))) return playback && play_key;
    auto decoded = [&](int slot) {
      const uint32_t bucket = _byteswap_ulong(cursor[slot]);
      const uint32_t index = _byteswap_ulong(cursor[slot + 1]);
      return bucket && index < 8 ? word(bucket + index * 228 + 240) : 0u;
    };
    const uint32_t a = decoded(11), b = decoded(14);
    const float fraction = number(cursor[0]);
    const bool pair = a && b == a + 1 && fraction >= 0 && fraction <= 1;
    const bool replay_flag = (word(module + 0x43DC) >> 24) == 1;
    // Paused Instant Replay can leave the broadcast replay flag clear.
    playback = replay_flag || (pair && a + 6 < key) || (playback && key == newest);
    if (playback) {
      if (!pair) return play_key != 0;
      // Fast scrubbing advances about 1.5 keys per frame at 60 Hz.
      // Confirm a large seek on the next coherent pair. A single stray
      // read must not teleport a linesman to another point in the clip.
      auto close = [](uint32_t x, uint32_t y) { return std::max(x, y) - std::min(x, y) <= 8; };
      if (play_key && !close(a, play_key) && !(pending_seek && close(a, pending_seek))) {
        pending_seek = a;
        return true;
      }
    }
    pending_seek = 0;
    if (!playback) {
      s.tick = key;
      if (!scene(s)) return false;
      if (newest != key) {
        crew.update(s);
        history[key % kHistory] = {key, crew};
        newest = key;
      }
    }
    if (!newest) return false;
    const auto& first = history[a % kHistory];
    const auto& next = history[b % kHistory];
    const bool known = pair && first.key == a;
    play_fraction = 0;
    if (playback && !known) {
      // Cuts sometimes skip a few recorded keys. Hold the closest pose
      // instead of dropping the whole crew. Allow a longer lead-in to
      // the first draw, before a skater pass has captured the uniform.
      for (unsigned off = 1; off <= 100; ++off) {
        const auto& prior = history[(a - off) % kHistory];
        if (a > off && prior.key == a - off) {
          play_key = prior.key;
          display = prior.formation;
          return true;
        }
        const auto& other = history[(a + off) % kHistory];
        if (other.key == a + off) {
          play_key = other.key;
          display = other.formation;
          return true;
        }
      }
      return false;
    }
    play_key = known ? a : newest;
    display = known ? first.formation : static_cast<const officials::Formation&>(crew);
    if (known && next.key == b && display.at_dot == next.formation.at_dot &&
        display.dropper == next.formation.dropper) {
      play_fraction = fraction;
      for (int i = 0; i < 4; ++i) {
        auto& p = display.skaters[i];
        const auto& q = next.formation.skaters[i];
        p.pos = p.pos + (q.pos - p.pos) * fraction;
        p.heading += std::remainder(q.heading - p.heading, 6.2831853f) * fraction;
        p.velocity = p.velocity + (q.velocity - p.velocity) * fraction;
        p.look += (q.look - p.look) * fraction;
        p.stride += (q.stride - p.stride) * fraction;
        p.drive += (q.drive - p.drive) * fraction;
        p.point += (q.point - p.point) * fraction;
        p.windup += (q.windup - p.windup) * fraction;
        p.perch += (q.perch - p.perch) * fraction;
        p.native += (q.native - p.native) * fraction;
        p.wave += (q.wave - p.wave) * fraction;
        p.raised += (q.raised - p.raised) * fraction;
      }
    }
    static const bool trace = std::getenv("NHL_OFFICIALS_TRACE") != nullptr;
    if (trace && frame % 10 == 0) {
      float clearance = 99.f;
      for (int j = 0; j < s.count; ++j)
        for (int i = 0; i < 2; ++i)
          clearance = std::min(clearance, (crew.skaters[i].pos - s.traffic[j].pos).length());
      REXLOG_INFO(
          "[officials] period={} phase={} clock={} drop={} key={} "
          "view={}/{}+{:.2f} replay={} puck={:.1f}/{:.1f} refs={:.1f}/{:.1f} "
          "lines={:.1f}/{:.1f} wall={} wave={:.1f}/{:.1f} arm={:.1f}/{:.1f} "
          "penalty={} refsUp={:.1f}/{:.1f} zone={}/{} off={}/{} clearance={:.2f} dropPos={:.1f}/{:.1f} "
          "back={} returning={} point={:.2f}/{:.2f} perch={:.2f}/{:.2f} refX={:.1f}/{:.1f} "
          "lineX={:.1f}/{:.1f} lineHop={:.2f}/{:.2f} reporting={}",
          s.period, s.phase, s.seconds, display.dropper, key, a, b, fraction, playback, s.puck.x, s.puck.z,
          display.skaters[0].pos.z, display.skaters[1].pos.z, display.skaters[2].pos.z,
          display.skaters[3].pos.z, crew.wall, display.skaters[2].wave, display.skaters[3].wave,
          display.skaters[2].raised, display.skaters[3].raised, s.penalty, display.skaters[0].raised,
          display.skaters[1].raised, s.zones[0].entered, s.zones[1].entered, s.zones[0].offside,
          s.zones[1].offside, clearance, display.skaters[display.dropper].pos.x,
          display.skaters[display.dropper].pos.z, crew.backing, crew.returning, display.skaters[0].point,
          display.skaters[1].point, display.skaters[0].perch, display.skaters[1].perch,
          display.skaters[0].pos.x, display.skaters[1].pos.x, display.skaters[2].pos.x,
          display.skaters[3].pos.x, display.skaters[2].perch, display.skaters[3].perch, display.reporting);
    }
    return true;
  }

  bool turn_drop = false, first_angle = false;
  int native_index() const {
    if (display.reporting >= 0) return display.reporting;
    return display.at_dot && !turn_drop ? display.dropper : -1;
  }
  bool original() const { return native_index() >= 0; }

  void prepare(NhlVkCommandProcessor& cp, Texture bones) {
    active = false;
    visible = 0;
    first_angle = turn_drop = false;
    bool ready = source != 0;
    for (int k = 0; k < 7; k++) ready &= parts[k].vs != nullptr;
    if (!ready) {
      // The first broadcast camera precedes the regular gameplay meshes.
      // Rotate the native palette directly until we have a full crew.
      const uint32_t phase = word(0x83C1D220);
      if (phase != 3 && phase != 2) return;
      Point puck;
      if (!position(word(0x83C1D274), puck, true) || std::abs(puck.z) > 3.f || !allocate()) return;
      Pose native;
      auto* src = memory->TranslatePhysical<const uint8_t*>(bones.base_address << 12);
      if (!ReadProcessMemory(GetCurrentProcess(), src + 120 * kRowBytes, &native, kPoseBytes, nullptr))
        return;
      const float hip = number(native.data[3]) + 1.094f * number(native.data[1]);
      if (std::abs(hip) > 6.f || !(hip < -.1f || (std::abs(hip) <= .1f && number(native.data[2]) > 0)))
        return;
      display.at_dot = display.holding = display.centre = true;
      display.dropper = 0;
      display.reporting = -1;
      first_angle = turn_drop = true;
      place(0, native);
      if (std::getenv("NHL_OFFICIALS_TRACE") && frame % 15 == 0)
        REXLOG_INFO("[officials-intro] phase={} hip={:.2f}", phase, hip);
      return;
    }
    Scene scene_data{};
    if (!timeline(scene_data)) return;
    Pose current;
    turn_drop = false;
    Step stock;
    bool have_stock = false;
    if (playback) {
      have_stock = recorded_step(stock);
    } else if (!display.at_dot && display.reporting < 0) {
      auto* src = memory->TranslatePhysical<const uint8_t*>(bones.base_address << 12);
      if (ReadProcessMemory(GetCurrentProcess(), src + 120 * kRowBytes, &current, kRowBytes, nullptr))
        have_stock = sample(current, stock);
    }
    if (display.at_dot && display.centre) {
      auto* src = memory->TranslatePhysical<const uint8_t*>(bones.base_address << 12);
      if (!ReadProcessMemory(GetCurrentProcess(), src + 120 * kRowBytes, &current, kPoseBytes, nullptr))
        return;
      // The simulation actor can still be approaching the dot at setup.
      // Use the rendered pelvis for this frame, including when scrubbing.
      const auto* m = current.data;
      const float hip_x = number(m[3]) + 1.094f * number(m[1]);
      turn_drop = std::abs(hip_x) > .1f ? hip_x < 0 : number(m[2]) > 0;
      static const bool trace = std::getenv("NHL_OFFICIALS_TRACE") != nullptr;
      if (trace && frame % 20 == 0)
        REXLOG_INFO("[officials-draw] drop={} hipX={:.2f} facingX={:.2f} turn={}", display.dropper, hip_x,
                    number(m[2]), turn_drop);
    }
    auto& regs = *cp.register_file_;
    for (unsigned i = 0; i < 4; ++i) {
      if (int(i) == native_index()) continue;
      const auto p = display.skaters[i].pos;
      auto clip = [&](unsigned j) {
        auto v = [&](unsigned r) { return std::bit_cast<float>(regs[0x4030 + r * 4 + j]); };
        return p.x * v(0) + v(1) + p.z * v(2) + v(3);
      };
      const float w = clip(3);
      if (!playback && nhl::frame_pacing::InGameplay() && regs[0x2104] == 15 &&
          (w < 0 || std::abs(clip(0)) > w + 3.f || std::abs(clip(1)) > w + 5.f))
        continue;
      place(i, current, have_stock ? &stock : nullptr);
      visible |= 1u << i;
    }
    active = true;
  }

  // The SDK primitive processor reads the three DMA registers directly,
  // including the vertex count and index address, even on indexed draws.
  static void snapshot(const rex::graphics::RegisterFile& regs, Part& part) {
    std::memcpy(part.flags, &regs[0x4900], sizeof(part.flags));
    std::memcpy(part.vsdata, &regs[0x4040], sizeof(part.vsdata));
    std::memcpy(part.psdata, &regs[0x4400], sizeof(part.psdata));
    std::memcpy(part.raster, &regs[0x2204], sizeof(part.raster));
    std::memcpy(part.dma, &regs[0x21fa], sizeof(part.dma));
    // Include the strip restart index (0xffff for skaters, zero for
    // rink triangles) or separate strips connect across the ice.
    std::memcpy(part.vertex, &regs[0x2100], sizeof(part.vertex));
    std::memcpy(part.program, &regs[0x2180], sizeof(part.program));
    std::memcpy(part.fetch, &regs[kFetch], sizeof(part.fetch));
    std::memcpy(part.skin, &regs[kRow], sizeof(part.skin));
  }

  void draw(NhlVkCommandProcessor& cp, bool major) {
    if (!visible) return;
    // The guest can cull each native mesh independently in a close-up.
    // Submit a complete uniform, head and equipment from one known LOD,
    // using the current skater pass's camera, even when no ref is in shot.
    const bool hd = detailed && detail[0].vs && detail[1].vs && detail[2].vs;
    auto& regs = *cp.register_file_;
    auto* vs = cp.active_vertex_shader_;
    auto* ps = cp.active_pixel_shader_;
    auto set = [&](unsigned reg, uint32_t value) {
      if (regs[reg] != value) cp.WriteRegister(reg, value);
    };
    auto write = [&](unsigned reg, const auto& data) {
      for (auto v : data) set(reg++, v);
    };
    auto bind = [&](unsigned slot, Texture t) {
      write(kFetch + 6 * slot, std::bit_cast<std::array<uint32_t, 6>>(t));
    };
    auto apply = [&](const Part& part) {
      write(0x4900, part.flags);
      write(0x4040, part.vsdata);
      write(0x4400, part.psdata);
      write(0x2204, part.raster);
      write(0x21fa, part.dma);
      write(0x2100, part.vertex);
      write(0x2180, part.program);
      write(kFetch, part.fetch);
      write(kRow, part.skin);
    };
    Part saved;
    snapshot(regs, saved);
    // An arena draw has no skin texture in slot 16. Reuse the known
    // skin layout, with all lookups redirected to our private page.
    auto bones = palette;
    bones.base_address = page;
    bones.size_2d.height = 31;
    for (unsigned k = 0; k < (hd ? std::size(detail) : std::size(parts)); ++k) {
      auto& part = hd ? detail[k] : parts[k];
      if (!part.vs) continue;
      cp.active_vertex_shader_ = part.vs;
      cp.active_pixel_shader_ = part.ps;
      apply(part);
      bind(16, bones);
      const auto jersey = regs.GetTextureFetch(1);
      for (unsigned i = 0; i < 4; ++i) {
        if (!(visible & (1u << i))) continue;
        if (i >= 2 && (k == 1 || (jersey.base_address == source && jersey.size_2d.width == 1023)))
          bind(1, stripes(jersey));
        set(kRow, std::bit_cast<uint32_t>((i * 3 + part.row + .5f) / 32.f));
        cp.rex::graphics::vulkan::VulkanCommandProcessor::IssueDraw(part.primitive, part.indices.count,
                                                                    &part.indices, major);
        ++cp.draws_this_frame_;
      }
    }
    apply(saved);

    cp.active_vertex_shader_ = vs;
    cp.active_pixel_shader_ = ps;
  }

  void begin_frame(NhlVkCommandProcessor& cp, Texture bones) {
    if (frame == cp.frames_total_) return;
    const uint32_t current = word(0x83C1D274);
    if (!current || current != match || word(word(0x83C31E9C) + 0x43D8) < newest) {
      clear();
      match = current;
    }
    frame = cp.frames_total_;
    previous = 0;
    rink_pass = false;
    palette = bones;
    prepare(cp, bones);
  }

  bool handle(NhlVkCommandProcessor& cp, rex::graphics::xenos::PrimitiveType type, unsigned count,
              IndexBufferInfo* indices, bool major) {
    auto& regs = *cp.register_file_;
    const auto bones = regs.GetTextureFetch(16);
    const auto shader = cp.active_vertex_shader()->ucode_data_hash();
    // The puck and its shadow have separate rigid models at c36..39.
    // Turn their translation with the referee only until the release.
    if ((active || first_angle) && display.holding && turn_drop &&
        ((shader == 0xdd540e5e24e2494bULL && count == 708) ||
         (shader == 0xd47e58069bc07b98ULL && count == 6) ||
         (shader == 0xf7cd0783d8bd4876ULL && count == 2247))) {
      const auto x = regs[0x409c], z = regs[0x409e];
      if (std::abs(std::bit_cast<float>(x)) < 3.f && std::abs(std::bit_cast<float>(z)) < 2.f) {
        cp.WriteRegister(0x409c, x ^ 0x80000000);
        cp.WriteRegister(0x409e, z ^ 0x80000000);
        cp.rex::graphics::vulkan::VulkanCommandProcessor::IssueDraw(type, count, indices, major);
        cp.WriteRegister(0x409c, x);
        cp.WriteRegister(0x409e, z);
        return true;
      }
    }
    // Each high-detail opaque pass begins with the same rink mesh.
    // A tight free-roam shot can cull every skater, including all three
    // native referee rows. Use the rink's camera and depth state here,
    // once per pass, even when no character draws follow.
    if (shader == 0x20eeb84c09ffe162ULL && count == 240 && regs[0x2104] == 15 && source &&
        palette.base_address) {
      begin_frame(cp, palette);
      if (active) {
        detailed = rink_pass = true;
        draw(cp, major);
      }
      return false;
    }
    if (count <= 20) return false;
    if (bones.format != rex::graphics::xenos::TextureFormat::k_32_32_32_32_FLOAT ||
        bones.size_2d.height != 159 || bones.size_2d.width != 383 || bones.tiled || bones.pitch != 12 ||
        !bones.base_address)
      return false;
    const float row = std::bit_cast<float>(regs[kRow]) * 160.f;

    const bool shadow = (shader == 0x7846333b29935ce1ULL || shader == 0x15c603521838fa6cULL) && row >= 120 &&
                        row < 123 && regs[0x2104] == 8;
    // Close-up and replay cameras use a second, high-detail skin shader.
    const bool body =
        shader == kBodyShader || shader == 0xd47a68d5c58edfecULL || shader == 0xe5ebd03181e061d2ULL;
    if (shadow || (count > 1000 && body && row < 121 && regs[0x2104] == 15)) {
      begin_frame(cp, bones);
      if (shadow) {
        if (!active) return false;
        auto swap = [&](Texture t) {
          unsigned j = kFetch + 96;
          for (auto value : std::bit_cast<std::array<uint32_t, 6>>(t)) cp.WriteRegister(j++, value);
        };
        auto extra = bones;
        extra.base_address = page;
        extra.size_2d.height = 31;
        auto old = regs[kRow];
        swap(extra);
        for (int i = 0; i < 4; ++i) {
          if (!(visible & (1u << i))) continue;
          cp.WriteRegister(kRow, std::bit_cast<uint32_t>((i * 3 + int(row) - 120 + .5f) / 32.f));
          cp.rex::graphics::vulkan::VulkanCommandProcessor::IssueDraw(type, count, indices, major);
          ++cp.draws_this_frame_;
        }
        swap(bones);
        cp.WriteRegister(kRow, old);
        return !original();
      }
      detailed = rink_pass || shader != kBodyShader;
      // Gameplay has two character passes, each with a group of skater draws.
      if (active && !rink_pass && (!previous || cp.draws_this_frame_ > previous + 100)) draw(cp, major);
      previous = cp.draws_this_frame_;
      if (row < 120) return false;
    }
    if (!(row >= 120 && row < 123)) return false;
    // Keep the high-detail colour meshes, including small material draws.
    // The earlier stencil pass has the same rows and no material texture.
    auto opening = [&]() {
      if (!first_angle || frame != cp.frames_total_ || shader == 0xf7cd0783d8bd4876ULL) return false;
      const auto old = regs[kRow];
      auto palette = bones;
      palette.base_address = page;
      palette.size_2d.height = 31;
      auto bind = [&](Texture t) {
        unsigned j = kFetch + 96;
        for (auto x : std::bit_cast<std::array<uint32_t, 6>>(t)) cp.WriteRegister(j++, x);
      };
      bind(palette);
      cp.WriteRegister(kRow, std::bit_cast<uint32_t>((int(row) - 120 + .5f) / 32.f));
      cp.rex::graphics::vulkan::VulkanCommandProcessor::IssueDraw(type, count, indices, major);
      cp.WriteRegister(kRow, old);
      bind(bones);
      return true;
    };
    if (detailed && shader != kBodyShader && regs[0x2104] == 15 && shader != 0xf7cd0783d8bd4876ULL &&
        active && frame == cp.frames_total_) {
      const auto shirt = regs.GetTextureFetch(1);
      const bool jersey = int(row) == 120 && shirt.size_2d.width == 1023 &&
                          (shader == 0xe5ebd03181e061d2ULL || shader == 0xd47a68d5c58edfecULL);
      // Do not swap in a newly visible LOD halfway through a replay.
      if (!playback && shirt.size_2d.width && (int(row) != 120 || shader != 0x8cfcb54b75eb6514ULL)) {
        for (unsigned k = jersey ? 1 : 0; k < std::size(detail); ++k) {
          if (k == 1 && !jersey) continue;
          auto& part = detail[k];
          if (!jersey && part.vs &&
              (part.indices.count != count || part.row != int(row) - 120 ||
               part.vs != cp.active_vertex_shader()))
            continue;
          part.vs = cp.active_vertex_shader();
          part.ps = cp.active_pixel_shader();
          part.indices = *indices;
          part.primitive = type;
          part.row = int(row) - 120;
          snapshot(regs, part);
          break;
        }
      }
      if (!original()) return true;
      if (!jersey || native_index() < 2) return false;
      auto put = [&](Texture t) {
        unsigned j = kFetch + 6;
        for (auto value : std::bit_cast<std::array<uint32_t, 6>>(t)) cp.WriteRegister(j++, value);
      };
      put(stripes(shirt));
      cp.rex::graphics::vulkan::VulkanCommandProcessor::IssueDraw(type, count, indices, major);
      put(shirt);
      return true;
    }
    for (unsigned k = 0; k < std::size(parts); ++k) {
      if (int(row) != (k < 4 ? 120 : k < 6 ? 121 : 122) || regs[0x2104] != 15) continue;
      constexpr uint64_t shaders[]{kBodyShader,           kBodyShader,           0x8cfcb54b75eb6514ULL,
                                   kBodyShader,           0x856418f1f39a8c84ULL, 0x5a0391b42b53888aULL,
                                   0xc279a2e7823abdccULL, 0x17bd51c7ca5aad7eULL, 0xea9609b9bcdd2515ULL};
      if (shader != shaders[k] || (k < 4 && regs.GetTextureFetch(1).size_2d.width + 1 != kWidths[k]) ||
          (k == 8 && count != 1536))
        continue;
      auto& part = parts[k];
      part.vs = cp.active_vertex_shader();
      part.ps = cp.active_pixel_shader();
      part.primitive = type;
      part.indices = *indices;
      part.row = int(row) - 120;
      snapshot(regs, part);
      if (k == 1 && !uniform(regs.GetTextureFetch(1))) {
        clear();
        return false;
      }
      if (!active || frame != cp.frames_total_) return opening();
      if (!original()) return true;
      if (k == 1 && native_index() >= 2) {
        auto old = regs.GetTextureFetch(1);
        auto bind = [&](Texture t) {
          unsigned j = kFetch + 6;
          for (auto value : std::bit_cast<std::array<uint32_t, 6>>(t)) cp.WriteRegister(j++, value);
        };
        bind(stripes(old));
        cp.rex::graphics::vulkan::VulkanCommandProcessor::IssueDraw(type, count, indices, major);
        bind(old);
        return true;
      }
    }
    return opening();
  }
};

}  // namespace nhl::graphics
