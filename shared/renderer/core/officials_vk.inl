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
  // Retain the match's static indexed mesh bindings, never its camera or targets.
  struct Part {
    rex::graphics::Shader *vs = nullptr, *ps = nullptr;
    IndexBufferInfo indices{};
    uint32_t fetch[192], c250[4];
    int row;
    uint32_t dma[3], flags[40], vsdata[232 * 4], psdata[256 * 4], raster[3];
    uint32_t offset, program, context;
  } parts[9]{};
  struct Pose {
    uint32_t data[kPoseBytes / 4];
  } poses[48]{};
  officials::Crew crew;
  unsigned samples = 0, last_sample = ~0u;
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
    source = samples = previous = visible = 0;
    last_sample = ~0u;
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

  bool position(uint32_t object, Point& p, bool puck = false, float ahead = 0) const {
    uint32_t body[23];
    if (!object || !read(word(object + 32), body, sizeof(body)) ||
        _byteswap_ulong(body[0]) != (puck ? 0x8229746Cu : 0x822974A0u))
      return false;
    p = {number(body[12]) + ahead * number(body[20]), number(body[14]) + ahead * number(body[22])};
    return std::abs(p.x) < 16 && std::abs(p.z) < 34;
  }

  bool scene(Scene& s) const {
    s.phase = word(0x83C1D220);
    s.seconds = word(0x83C876B0) & 65535;
    s.tick = word(0x83C875B0);
    s.period = word(0x83C876B8);
    if ((s.phase != 3 && s.phase != 4) || s.period > 20 || !position(word(0x83C1D274), s.puck, true) ||
        !position(word(0x83C1D3B8), s.native))
      return false;
    for (unsigned team = 0; team < 2; ++team) {
      uint32_t slots[7];
      if (!read(word(0x83C1D26C + team * 4) + 424, slots, sizeof(slots))) continue;
      for (auto slot : slots)
        if (position(_byteswap_ulong(slot), s.traffic[s.count], false, 8.f)) ++s.count;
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
    if (!ReadProcessMemory(GetCurrentProcess(), memory->TranslatePhysical(t.mip_address << 12),
                           original, kJerseyBytes, nullptr)) return false;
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

  // Each official uses three rows (body, head, helmet) of 128 affine skin
  // transforms. Orient the hips toward play, rotating all joint bases as well
  // as translations. Keep the original vertical motion and skate height.
  void place(unsigned i, const Pose& pose) {
    const auto& player = crew.skaters[i];
    const auto* m = pose.data;
    const float turn = player.heading - std::atan2(number(m[2]), number(m[10]));
    const float c = std::cos(turn), s = std::sin(turn);
    const float x = number(m[3]) + .4f * number(m[2]);
    const float z = number(m[11]) + .4f * number(m[10]);
    auto* dst = memory->TranslateVirtual<uint32_t*>(allocation + i * kPoseBytes);
    auto encode = [](float f) { return _byteswap_ulong(std::bit_cast<uint32_t>(f)); };
    for (unsigned n = 0; n < 384; ++n, m += 12, dst += 12) {
      for (int j = 0; j < 4; ++j) {
        const float a = number(m[j]) - (j == 3 ? x : 0);
        const float b = number(m[j + 8]) - (j == 3 ? z : 0);
        dst[j] = encode(c * a + s * b + (j == 3 ? player.pos.x : 0));
        dst[j + 4] = m[j + 4];
        dst[j + 8] = encode(c * b - s * a + (j == 3 ? player.pos.z : 0));
      }
    }
  }

  void prepare(NhlVkCommandProcessor& cp, Texture bones) {
    active = false;
    visible = 0;
    if (!source) return;
    for (int k = 0; k < 7; k++)
      if (!parts[k].vs) return;
    Scene scene_data{};
    if (!scene(scene_data)) return;
    crew.update(scene_data);
    // Keep a neutral approach pose through the draw. Sample skating only
    // after release, offsetting the three supporting skaters' stride phases.
    if (!samples || (crew.live && !crew.nativeAtDot() && scene_data.tick != last_sample)) {
      auto* src = memory->TranslatePhysical<const uint8_t*>(bones.base_address << 12);
      if (!ReadProcessMemory(GetCurrentProcess(), src + 120 * kRowBytes, &poses[samples % 48],
                             kPoseBytes, nullptr)) return;
      ++samples;
      last_sample = scene_data.tick;
    }
    auto& regs = *cp.register_file_;
    for (unsigned i = 0; i < 4; ++i) {
      if (i == crew.dropper && crew.nativeAtDot()) continue;
      const auto p = crew.skaters[i].pos;
      auto clip = [&](unsigned j) {
        auto v = [&](unsigned r) { return std::bit_cast<float>(regs[0x4030 + r * 4 + j]); };
        return p.x * v(0) + v(1) + p.z * v(2) + v(3);
      };
      const float w = clip(3);
      if (w < 0 || std::abs(clip(0)) > w + 3.f || std::abs(clip(1)) > w + 5.f) continue;
      const unsigned delay = std::min(samples - 1, 7 * i);
      place(i, poses[(samples - 1 - delay) % 48]);
      visible |= 1u << i;
    }
    static const bool trace = std::getenv("NHL_OFFICIALS_TRACE") != nullptr;
    if (trace && frame % 30 == 0)
      REXLOG_INFO(
          "[officials] period={} phase={} clock={} drop={} visible={} puck_z={:.1f} refs={:.1f}/{:.1f} "
          "lines={:.1f}/{:.1f}",
          scene_data.period, scene_data.phase, scene_data.seconds, crew.dropper, visible, scene_data.puck.z,
          crew.skaters[0].pos.z, crew.skaters[1].pos.z, crew.skaters[2].pos.z, crew.skaters[3].pos.z);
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
    for (unsigned k = 0; k < std::size(parts); ++k) {
      auto& part = parts[k];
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
    if (bones.format != rex::graphics::xenos::TextureFormat::k_32_32_32_32_FLOAT ||
        bones.size_2d.height != 159 || bones.size_2d.width != 383 || bones.tiled || bones.pitch != 12 ||
        !bones.base_address)
      return false;
    const float row = std::bit_cast<float>(regs[kRow]) * 160.f;
    const auto shader = cp.active_vertex_shader()->ucode_data_hash();
    const bool shadow = (shader == 0x7846333b29935ce1ULL || shader == 0x15c603521838fa6cULL) && row >= 120 &&
                        row < 123 && regs[0x2104] == 8;
    if (shadow || (count > 1000 && shader == kBodyShader && row < 120 && regs[0x2104] == 15)) {
      if (frame != cp.frames_total_) {
        const uint32_t current = word(0x83C1D274);
        if (!current || current != match || word(0x83C875B0) < crew.last) {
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
        return !crew.nativeAtDot();
      }
      // Gameplay has two character passes, each with a group of skater draws.
      if (active && (!previous || cp.draws_this_frame_ > previous + 100)) draw(cp, type, major);
      previous = cp.draws_this_frame_;
      return false;
    }
    if (!(row >= 120 && row < 123)) return false;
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
      if (!crew.nativeAtDot()) return true;
      if (k == 1 && crew.dropper >= 2) {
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
