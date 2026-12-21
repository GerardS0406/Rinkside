// Included by nhl_vk_backend.cpp after the SDK headers.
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
    uint32_t fetch[192], c250[4];
    int row;
    uint32_t dma[3], flags[40], vsdata[232 * 4], psdata[256 * 4], raster[3];
    uint32_t offset, program, context;
  } parts[9]{}, detail[16]{};
  uint64_t last_detail = 0;
  bool cached_detail = false;
  struct Pose {
    uint32_t data[kPoseBytes / 4];
  } poses[48]{};
  officials::Crew crew;
  unsigned samples = 0;
  uint32_t allocation = 0, page = 0, source = 0;
  uint32_t match = 0;
  uint64_t frame = ~0ull;
  unsigned previous = 0, visible = 0;
  bool active = false;
  Memory* memory = nullptr;

  ~Officials() {
    if (allocation) memory->SystemHeapFree(allocation);
  }

  void clear() {
    for (auto& part : parts) part.vs = nullptr;
    for (auto& part : detail) part.vs = nullptr;
    last_detail = 0;
    source = samples = previous = visible = 0;
    newest = 0;
    std::fill(history.begin(), history.end(), Sample{});
    crew = {};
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

  bool scene(Scene& s) const {
    s.phase = word(0x83C1D220);
    s.seconds = word(0x83C876B0) & 65535;
    s.period = word(0x83C876B8);
    if ((s.phase < 3 || s.phase > 7) || s.period > 20 ||
        !position(word(0x83C1D274), s.puck, true, &s.ahead) || !position(word(0x83C1D3B8), s.native))
      return false;
    for (unsigned team = 0; team < 2; ++team) {
      uint32_t slots[7];
      if (!read(word(0x83C1D26C + team * 4) + 424, slots, sizeof(slots))) continue;
      for (int i = 0; i < 7; ++i) {
        auto& t = s.traffic[s.count];
        if (!position(_byteswap_ulong(slots[i]), t.pos, false, &t.ahead)) continue;
        t.team = team;
        t.goalie = i == 0;
        ++s.count;
      }
    }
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
    if (!allocation) {
      allocation =
          memory->SystemHeapAlloc(kPaletteBytes + kJerseyBytes, 4096, rex::memory::kSystemHeapPhysical);
      if (!allocation) return false;
      page = memory->GetPhysicalAddress(allocation) >> 12;
    }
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

  // The referee skin uses one 3x4 matrix per joint. Rotate each arm
  // about its own shoulder and elbow, carrying the hand and fingers along.
  struct Vec {
    float x, y, z;
    Vec operator+(Vec b) const { return {x + b.x, y + b.y, z + b.z}; }
    Vec operator-(Vec b) const { return {x - b.x, y - b.y, z - b.z}; }
    Vec operator*(float k) const { return {x * k, y * k, z * k}; }
    float dot(Vec b) const { return x * b.x + y * b.y + z * b.z; }
    Vec cross(Vec b) const { return {y * b.z - z * b.y, z * b.x - x * b.z, x * b.y - y * b.x}; }
    Vec unit() const { return *this * (1.f / std::sqrt(std::max(.000001f, dot(*this)))); }
  };

  static uint32_t encode(float f) { return _byteswap_ulong(std::bit_cast<uint32_t>(f)); }

  static void signal(uint32_t* data, const officials::Skater& skater, bool left) {
    const float lift = left ? skater.raised : 0.f;
    const float weight = std::max(skater.wave, lift);
    if (weight <= 0) return;
    const int upper = left ? 49 : 80;
    const float sign = left ? 1.f : -1.f;
    const Vec side{sign * std::cos(skater.heading), 0, -sign * std::sin(skater.heading)};
    const Vec forward{std::sin(skater.heading), 0, std::cos(skater.heading)};
    auto column = [](const uint32_t* m, int j) {
      return Vec{number(m[j]), number(m[j + 4]), number(m[j + 8])};
    };
    auto joint = [&](int n, float x, float y, float z) {
      const auto* m = data + 12 * n;
      return column(m, 3) + column(m, 0) * (sign * x) + column(m, 1) * y + column(m, 2) * z;
    };
    auto aim = [&](int begin, Vec pivot, Vec tip, Vec target) {
      const Vec axis = (tip - pivot).unit();
      const Vec cross = axis.cross(target.unit());
      const Vec normal = cross.unit();
      const float angle = weight * std::acos(std::clamp(axis.dot(target.unit()), -1.f, 1.f));
      if (cross.dot(cross) < .000001f) return;
      const float c = std::cos(angle), s = std::sin(angle);
      for (int n = begin; n < upper + 30; ++n) {
        auto* m = data + 12 * n;
        for (int j = 0; j < 4; ++j) {
          const Vec origin = j == 3 ? pivot : Vec{};
          const Vec v = column(m, j) - origin;
          const Vec u = origin + v * c + normal.cross(v) * s + normal * (normal.dot(v) * (1 - c));
          m[j] = encode(u.x);
          m[j + 4] = encode(u.y);
          m[j + 8] = encode(u.z);
        }
      }
    };
    // Bind-space points for this model's arm chains.
    const Vec shoulder = joint(upper, .212f, 1.556f, -.026f);
    auto elbow = [&] { return joint(upper + 2, .406f, 1.397f, .045f); };
    const Vec up{0, 1, 0};
    const Vec out = side * (1.f - .88f * lift) + up * lift;
    aim(upper, shoulder, elbow(), out + forward * .12f);
    aim(upper + 2, elbow(), joint(upper + 5, .49f, 1.335f, .28f), out + forward * .04f);
  }

  // Each official uses three rows (body, head, helmet) of 128 affine skin
  // transforms. Orient the hips toward play, rotating all joint bases as well
  // as translations. Keep the original vertical motion and skate height.
  void place(unsigned i, const Pose& pose) {
    const auto& player = display.skaters[i];
    const auto* m = pose.data;
    // Anchor the hips at their bind-space pivot. Using the translation
    // alone makes every weight shift of the source skater slide all four.
    const bool reverse = display.at_dot && i == display.dropper && display.rotate;
    const float turn = reverse ? 3.14159265f : player.heading - std::atan2(number(m[2]), number(m[10]));
    const float c = std::cos(turn), s = std::sin(turn);
    const float x = reverse ? 0.f : number(m[3]) + 1.094f * number(m[1]);
    const float z = reverse ? 0.f : number(m[11]) + 1.094f * number(m[9]);
    const Point pos = reverse ? Point{} : player.pos;
    auto* data = memory->TranslateVirtual<uint32_t*>(allocation + i * kPoseBytes);
    auto* dst = data;
    for (unsigned n = 0; n < 384; ++n, m += 12, dst += 12) {
      for (int j = 0; j < 4; ++j) {
        const float a = number(m[j]) - (j == 3 ? x : 0);
        const float b = number(m[j + 8]) - (j == 3 ? z : 0);
        dst[j] = encode(c * a + s * b + (j == 3 ? pos.x : 0));
        dst[j + 4] = m[j + 4];
        dst[j + 8] = encode(c * b - s * a + (j == 3 ? pos.z : 0));
      }
    }
    if (i >= 2) {
      signal(data, player, true);
      signal(data, player, false);
    }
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

  uint32_t decoded(uint32_t cursor) const {
    const uint32_t bucket = word(cursor), index = word(cursor + 4);
    return bucket && index < 8 ? word(bucket + index * 228 + 240) : 0;
  }

  bool timeline(Scene& s) {
    const uint32_t module = word(0x83C31E9C);
    if (!module) return false;
    const uint32_t key = word(module + 0x43D8);
    playback = (word(module + 0x43DC) >> 24) == 1;
    if (!key) return false;
    const uint32_t shown = decoded(0x83BE37A4);
    // The pause menu can scrub without setting the broadcast replay flag.
    playback |= shown && shown + 6 < key;
    if (!playback) {
      if (!scene(s)) return false;
      if (newest != key) {
        s.tick = key;
        crew.update(s);
        history[key % kHistory] = {key, crew};
        newest = key;
      }
    }
    if (!newest) return false;
    const uint32_t a = shown, b = decoded(0x83BE37B0);
    const float fraction = std::bit_cast<float>(word(0x83BE3778));
    const auto& first = history[a % kHistory];
    const auto& next = history[b % kHistory];
    const bool known = a && first.key == a;
    if (playback && !known) {
      // At the first draw the game can start recording before the camera
      // first shows an official. Use the first available setup for that lead-in.
      for (unsigned off = 1; off <= 100; ++off) {
        const auto& other = history[(a + off) % kHistory];
        if (other.key == a + off && (off < 4 || other.formation.at_dot)) {
          display = other.formation;
          return true;
        }
      }
      return false;
    }
    display = known ? first.formation : static_cast<const officials::Formation&>(crew);
    if (known && b == a + 1 && next.key == b && fraction >= 0 && fraction <= 1 &&
        display.at_dot == next.formation.at_dot && display.dropper == next.formation.dropper) {
      for (int i = 0; i < 4; ++i) {
        auto& p = display.skaters[i];
        const auto& q = next.formation.skaters[i];
        p.pos = p.pos + (q.pos - p.pos) * fraction;
        p.heading += std::remainder(q.heading - p.heading, 6.2831853f) * fraction;
        p.wave += (q.wave - p.wave) * fraction;
        p.raised += (q.raised - p.raised) * fraction;
      }
    }
    static const bool trace = std::getenv("NHL_OFFICIALS_TRACE") != nullptr;
    if (trace && frame % 10 == 0)
      REXLOG_INFO(
          "[officials] period={} phase={} clock={} drop={} key={} "
          "view={}/{}+{:.2f} replay={} puck={:.1f}/{:.1f} refs={:.1f}/{:.1f} "
          "lines={:.1f}/{:.1f} wall={} wave={:.1f}/{:.1f} arm={:.1f}/{:.1f}",
          s.period, s.phase, s.seconds, display.dropper, key, a, b, fraction, playback, s.puck.x, s.puck.z,
          display.skaters[0].pos.z, display.skaters[1].pos.z, display.skaters[2].pos.z,
          display.skaters[3].pos.z, crew.wall, display.skaters[2].wave, display.skaters[3].wave,
          display.skaters[2].raised, display.skaters[3].raised);
    return true;
  }

  bool original() const { return display.at_dot && !display.rotate; }

  void prepare(NhlVkCommandProcessor& cp, Texture bones) {
    active = false;
    visible = 0;
    cached_detail = false;
    if (!source) return;
    for (int k = 0; k < 7; k++)
      if (!parts[k].vs) return;
    Scene scene_data{};
    if (!timeline(scene_data)) return;
    // The game's palette already includes fractional playback. Sample every
    // presented frame so strides don't advance in 30 Hz steps. A draw uses
    // its actual release animation only for the dropping official.
    auto* src = memory->TranslatePhysical<const uint8_t*>(bones.base_address << 12);
    Pose current;
    if (!ReadProcessMemory(GetCurrentProcess(), src + 120 * kRowBytes, &current, kPoseBytes, nullptr)) return;
    if (!samples || (!display.at_dot && !playback && scene_data.phase == 4)) {
      poses[samples % 48] = current;
      ++samples;
    }
    auto& regs = *cp.register_file_;
    for (unsigned i = 0; i < 4; ++i) {
      if (i == display.dropper && original()) continue;
      const auto p = display.skaters[i].pos;
      auto clip = [&](unsigned j) {
        auto v = [&](unsigned r) { return std::bit_cast<float>(regs[0x4030 + r * 4 + j]); };
        return p.x * v(0) + v(1) + p.z * v(2) + v(3);
      };
      const float w = clip(3);
      if (!playback && (w < 0 || std::abs(clip(0)) > w + 3.f || std::abs(clip(1)) > w + 5.f)) continue;
      const unsigned delay = std::min(samples - 1, 7 * i);
      const bool direct = (display.at_dot && i == display.dropper) ||
                          (!display.at_dot && (playback || !nhl::frame_pacing::InGameplay()));
      place(i, direct ? current : poses[(samples - 1 - delay) % 48]);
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
    part.offset = regs[0x2102];
    part.program = regs[0x2180];
    part.context = regs[0x2181];
    std::memcpy(part.fetch, &regs[kFetch], sizeof(part.fetch));
    std::memcpy(part.c250, &regs[0x4000 + 250 * 4], sizeof(part.c250));
  }

  void draw(NhlVkCommandProcessor& cp, rex::graphics::xenos::PrimitiveType type, bool major) {
    if (!visible) return;
    const bool hd = cp.active_vertex_shader()->ucode_data_hash() != kBodyShader;
    if (hd) {
      // Prefer the native high-detail draws, including variable equipment,
      // while the source skater is in shot. Retain a set for the camera
      // following a different official into the opposite end.
      if (last_detail + 1 >= frame || !detail[0].vs || !detail[1].vs || display.at_dot) return;
      cached_detail = true;
    }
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
      set(0x2102, part.offset);
      set(0x2180, part.program);
      set(0x2181, part.context);
      write(kFetch, part.fetch);
      write(0x4000 + 250 * 4, part.c250);
    };
    Part saved;
    snapshot(regs, saved);
    const auto old_row = regs[kRow];
    auto bones = regs.GetTextureFetch(16);
    bones.base_address = page;
    bones.size_2d.height = 31;
    for (unsigned k = 0; k < (hd ? std::size(detail) : std::size(parts)); ++k) {
      auto& part = hd ? detail[k] : parts[k];
      if (!part.vs) continue;
      cp.active_vertex_shader_ = part.vs;
      cp.active_pixel_shader_ = part.ps;
      apply(part);
      bind(16, bones);
      for (unsigned i = 0; i < 4; ++i) {
        if (!(visible & (1u << i))) continue;
        if (k == 1 && i >= 2) bind(1, stripes(regs.GetTextureFetch(1)));
        set(kRow, std::bit_cast<uint32_t>((i * 3 + part.row + .5f) / 32.f));
        cp.rex::graphics::vulkan::VulkanCommandProcessor::IssueDraw(type, part.indices.count, &part.indices,
                                                                    major);
        ++cp.draws_this_frame_;
      }
    }
    apply(saved);

    set(kRow, old_row);
    cp.active_vertex_shader_ = vs;
    cp.active_pixel_shader_ = ps;
  }

  bool handle(NhlVkCommandProcessor& cp, rex::graphics::xenos::PrimitiveType type, unsigned count,
              IndexBufferInfo* indices, bool major) {
    auto& regs = *cp.register_file_;
    const auto bones = regs.GetTextureFetch(16);
    const auto shader = cp.active_vertex_shader()->ucode_data_hash();
    // The puck and its shadow have separate rigid models at c36..39.
    // Turn their translation with the referee only until the release.
    if (active && display.at_dot && display.rotate &&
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
    if (shadow || (count > 1000 && body && row < 120 && regs[0x2104] == 15)) {
      if (frame != cp.frames_total_) {
        const uint32_t current = word(0x83C1D274);
        if (!current || current != match || word(word(0x83C31E9C) + 0x43D8) < newest) {
          clear();
          match = current;
        }
        frame = cp.frames_total_;
        previous = 0;
        prepare(cp, bones);
      }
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
      // Gameplay has two character passes, each with a group of skater draws.
      if (active && (!previous || cp.draws_this_frame_ > previous + 100)) draw(cp, type, major);
      previous = cp.draws_this_frame_;
      return false;
    }
    if (!(row >= 120 && row < 123)) return false;
    // Replay and broadcast cuts use different materials and a depth pass.
    // Cache the coloured parts by material and mesh, not by a fixed LOD.
    if (!nhl::frame_pacing::InGameplay() && regs[0x2104] == 15 && count >= 100 &&
        shader != 0xf7cd0783d8bd4876ULL) {
      const auto shirt = regs.GetTextureFetch(1);
      const bool jersey = int(row) == 120 && shirt.size_2d.width == 1023 &&
                          (shader == 0xe5ebd03181e061d2ULL || shader == 0xd47a68d5c58edfecULL);
      if (shirt.size_2d.width && frame == cp.frames_total_) {
        last_detail = frame;
        for (unsigned k = jersey ? 1 : 0; k < std::size(detail); ++k) {
          if (k == 1 && !jersey) continue;
          auto& part = detail[k];
          if (!jersey && part.vs && (part.indices.count != indices->count || part.row != int(row) - 120))
            continue;
          part.vs = cp.active_vertex_shader();
          part.ps = cp.active_pixel_shader();
          part.indices = *indices;
          part.row = int(row) - 120;
          snapshot(regs, part);
          break;
        }
      }
      if (!active || frame != cp.frames_total_) return false;
      if (cached_detail) return !original();
      const auto orig = regs[kRow];
      auto extra = bones;
      extra.base_address = page;
      extra.size_2d.height = 31;
      auto put = [&](unsigned slot, Texture t) {
        unsigned j = kFetch + 6 * slot;
        for (auto value : std::bit_cast<std::array<uint32_t, 6>>(t)) cp.WriteRegister(j++, value);
      };
      put(16, extra);
      for (int i = 0; i < 4; ++i) {
        if (!(visible & (1 << i))) continue;
        if (jersey && i >= 2) put(1, stripes(shirt));
        cp.WriteRegister(kRow, std::bit_cast<uint32_t>((i * 3 + int(row) - 120 + .5f) / 32.f));
        cp.rex::graphics::vulkan::VulkanCommandProcessor::IssueDraw(type, count, indices, major);
        ++cp.draws_this_frame_;
      }
      put(16, bones);
      cp.WriteRegister(kRow, orig);
      if (original() && jersey && display.dropper >= 2) {
        put(1, stripes(shirt));
        cp.rex::graphics::vulkan::VulkanCommandProcessor::IssueDraw(type, count, indices, major);
        put(1, shirt);
        return true;
      }
      if (jersey) put(1, shirt);
      return !original();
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
      part.indices = *indices;
      part.row = int(row) - 120;
      snapshot(regs, part);
      if (k == 1 && !uniform(regs.GetTextureFetch(1))) {
        clear();
        return false;
      }
      if (!active || frame != cp.frames_total_) return false;
      if (!original()) return true;
      if (k == 1 && display.dropper >= 2) {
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
    return false;
  }
};

}  // namespace nhl::graphics
