// Draws what the command reader reads, with Vulkan 1.3. See documentation/renderer-direct.md.
#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "command_reader.h"
#include "shader_converter.h"
#include "texture.h"

namespace nhl::direct {

struct RendererDevice {
  VkPhysicalDevice physical;
  VkDevice device;
  VkQueue queue;
  uint32_t queue_family;
};

// GLSL to SPIR-V. Empty on failure.
using ShaderCompiler = std::function<std::vector<uint32_t>(const std::string& glsl, bool pixel, std::string& error)>;

struct RendererSettings {
  int anisotropy = 5;  // For textures with mips: 0 off, 1 to 5 for 1x to 16x, -1 as the game asks.
};

class Renderer : public CommandReader::Sink {
 public:
  RendererSettings settings;
  struct Counts {
    double waited = 0;  // Seconds spent waiting for the GPU.
    uint64_t draws = 0, skipped = 0, passes = 0, copies = 0, pipelines = 0, texture_uploads = 0, upload_bytes = 0,
             parameter_bytes = 0, index_conversions = 0, frames = 0, merged = 0;
  };

  Renderer(const RendererDevice& device, ShaderCompiler compiler);
  ~Renderer() override;
  bool ok() const { return ok_; }

  void Draw(const CommandReader& state, const DrawCommand& draw) override;
  void Swap(uint32_t address, uint32_t width, uint32_t height) override;
  // Guest memory changed. Everything counts as changed at the start.
  void MemoryWritten(uint32_t address, uint32_t size);

  // Waits for the GPU and returns a picture as RGBA: the last one shown, or the one copied to an address.
  // Depth comes back as grey.
  bool ReadPicture(std::vector<uint32_t>& rgba, uint32_t& width, uint32_t& height, uint32_t address = 0);
  std::vector<uint32_t> CopiedAddresses() const;

  // Things the renderer cannot do (yet) that the game asked for, with how often.
  const std::map<std::string, uint32_t>& problems() const { return problems_; }
  const Counts& counts() const { return counts_; }

 private:
  static constexpr uint32_t kFrames = 3, kPageBits = 12, kPages = kMemorySize >> kPageBits, kTableSize = 16384;

  struct Memory {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    uint8_t* data = nullptr;
    VkDeviceSize size = 0;
  };
  struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;  // Attachments only.
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    uint32_t width = 0, height = 0;
  };
  // Memory filled front to back during a frame.
  struct Ring {
    std::vector<Memory> blocks;
    size_t block = 0;
    VkDeviceSize used = 0;
  };
  struct Frame {
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer uploads = VK_NULL_HANDLE, commands = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    bool submitted = false;
    Ring parameters, staging;
    std::vector<VkDescriptorSet> sets;  // One per parameter block.
    std::vector<Image> dead_images;
    std::vector<VkImageView> dead_views;
  };
  struct Slice {
    uint8_t* data;
    VkBuffer buffer;
    VkDeviceSize offset;
    size_t block;
  };
  struct TargetKey {
    uint32_t base, pitch, samples;
    bool depth;
    auto operator<=>(const TargetKey&) const = default;
  };
  struct Target {
    TargetKey key;
    Image image;
  };
  struct Clear {
    uint32_t base, pitch;  // Pitch and rectangle in samples.
    bool depth;
    uint32_t left, top, right, bottom;
    float color[4];
    float z;
    uint32_t stencil, aspects;
  };
  // A picture the GPU copied out of a target, by guest address.
  struct Copy {
    Image image;
    uint32_t pitch = 0;
    bool depth = false, swapped = false;
    uint64_t frame = 0, version = 0;
  };
  struct Texture {
    TextureDescription description;
    Image image;
    uint64_t version = 0;
    uint64_t checked = ~0ull;
  };
  // A texture constant with the filters one shader wants.
  struct Binding {
    std::array<uint32_t, 7> key;
    TextureKind kind;
    TextureParameters parameters;
    uint32_t index = 0;
    uint64_t checked = ~0ull;
    VkImage bound = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
  };
  struct Shader {
    ShaderCode code;
    ConvertOptions options;
    ConvertedShader converted;
    VkShaderModule module = VK_NULL_HANDLE;
    uint32_t id = 0;
  };
  struct Indices {
    VkBuffer buffer;
    VkDeviceSize offset;
    uint64_t version, checked;
  };
  struct KeyHash {
    template <typename T, size_t N>
    size_t operator()(const std::array<T, N>& key) const {
      return size_t(HashWords(reinterpret_cast<const uint32_t*>(key.data()), sizeof(key) / 4));
    }
  };

  void Problem(const std::string& what) { ++problems_[what]; }
  bool Check(VkResult result, const char* what);

  uint32_t MemoryType(uint32_t bits, VkMemoryPropertyFlags want, VkMemoryPropertyFlags avoid = 0) const;
  Memory MakeBuffer(VkDeviceSize size, VkBufferUsageFlags usage, bool host, bool fast);
  Image MakeImage(VkFormat format, uint32_t width, uint32_t height, uint32_t depth, uint32_t layers, uint32_t levels,
                  uint32_t samples, VkImageUsageFlags usage, bool is_3d, bool cube);
  VkImageView MakeView(const Image& image, VkImageViewType type, VkImageAspectFlags aspect, VkComponentMapping swizzle);
  void Destroy(Image& image);
  Slice Take(Ring& ring, VkDeviceSize size, VkDeviceSize alignment, bool parameters);
  void Barrier(VkCommandBuffer commands, Image& image, VkImageLayout to);

  void BeginFrame();
  void Submit();

  void UseMemory(uint32_t address, uint32_t size);
  uint64_t Version(uint32_t address, uint32_t size) const;

  bool RecordClear(const CommandReader& state);
  void CopyOut(const CommandReader& state);
  Target& GetTarget(const TargetKey& key, uint32_t height);
  void BeginPass(const TargetKey* color, const TargetKey* depth, uint32_t height);
  void EndPass();
  void ApplyClears();

  Shader* GetShader(const ShaderCode& code, const ConvertOptions& options);
  VkPipeline GetPipeline(const std::array<uint32_t, 6>& key, Shader* vertex, Shader* pixel);
  Binding& GetBinding(const uint32_t* fetch, const TextureUse& use);
  void Refresh(Binding& binding);
  Texture* GetTexture(const uint32_t* fetch, const TextureDescription& description);
  void Upload(Texture& texture);
  VkSampler GetSampler(const uint32_t* fetch, uint32_t filters);
  bool GetIndices(const CommandReader& state, const DrawCommand& draw, Indices& out);

  RendererDevice device_;
  ShaderCompiler compiler_;
  bool ok_ = false;
  VkPhysicalDeviceMemoryProperties memory_types_;
  VkPhysicalDeviceLimits limits_;
  std::map<std::string, uint32_t> problems_;
  Counts counts_;
  const uint8_t* guest_ = nullptr;

  Frame frames_[kFrames];
  uint64_t frame_ = 0;
  Frame* now_ = nullptr;  // Null between frames.

  // Copy of guest memory on the GPU.
  Memory gpu_guest_;
  std::vector<uint64_t> page_version_;
  std::vector<uint8_t> page_stale_;
  std::vector<uint64_t> page_frame_;
  std::vector<uint8_t*> page_staging_;
  std::vector<VkBufferCopy> page_copies_;
  std::vector<std::pair<VkBuffer, size_t>> page_copy_groups_;
  uint64_t version_ = 1;

  VkDescriptorSetLayout parameter_layout_ = VK_NULL_HANDLE, table_layout_ = VK_NULL_HANDLE, copy_layout_ = VK_NULL_HANDLE;
  VkDescriptorPool parameter_pool_ = VK_NULL_HANDLE, table_pool_ = VK_NULL_HANDLE;
  VkDescriptorSet table_ = VK_NULL_HANDLE;
  VkPipelineLayout layout_ = VK_NULL_HANDLE, copy_pipeline_layout_ = VK_NULL_HANDLE;
  VkPipelineCache pipeline_cache_ = VK_NULL_HANDLE;
  std::map<uint32_t, VkPipeline> depth_copies_;  // By sample count.

  std::map<TargetKey, std::unique_ptr<Target>> targets_;
  std::map<std::pair<uint32_t, bool>, TargetKey> last_writer_;  // By base and kind.
  std::vector<Clear> clears_;
  std::unordered_map<uint32_t, std::unique_ptr<Copy>> copies_;
  Target* pass_color_ = nullptr;
  Target* pass_depth_ = nullptr;
  bool in_pass_ = false;

  std::unordered_map<std::array<uint64_t, 2>, std::unique_ptr<Shader>, KeyHash> shaders_;
  std::unordered_map<std::array<uint32_t, 6>, VkPipeline, KeyHash> pipelines_;
  std::unordered_map<std::array<uint32_t, 6>, std::unique_ptr<Texture>, KeyHash> textures_;
  std::unordered_map<std::array<uint32_t, 7>, std::unique_ptr<Binding>, KeyHash> bindings_;
  std::unordered_map<uint64_t, VkSampler> samplers_;
  std::unordered_map<std::array<uint32_t, 4>, Indices, KeyHash> indices_;
  Memory index_heap_;
  VkDeviceSize index_used_ = 0;
  Memory quads_;
  uint32_t table_used_[3] = {};
  uint64_t copy_generation_ = 0;

  // What the command buffer has bound.
  struct Bound {
    VkPipeline pipeline = VK_NULL_HANDLE;
    std::array<uint32_t, 12> state;
    std::array<float, 6> viewport;
    VkBuffer index_buffer = VK_NULL_HANDLE;
    VkDeviceSize index_offset = 0;
    VkIndexType index_type = VK_INDEX_TYPE_UINT16;
    bool valid = false;
  } bound_;

  Copy* shown_ = nullptr;
};

}  // namespace nhl::direct
