// Experimental offline renderer, included in a local copy of the SDK driver.
// See tools/build/macos/direct.py and documentation/macos.md.
#import <Metal/Metal.h>

#include <bit>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#define VK_USE_PLATFORM_METAL_EXT
#include "gpu/xenos/command_processor.h"
#include "gpu/xenos/physical_memory.h"
#include "gpu/xenos/xenos_graphics_driver_base.h"
#include "renderer.h"
#include "rex/platform/sync.h"
#include "rex/ui/metal/metal_presenter.h"
#include "shader_store.h"
#include "tool/compile.h"

namespace rex::gpu::metal {
namespace {
using namespace nhl::direct;

struct Device {
  VkInstance instance = VK_NULL_HANDLE;
  RendererDevice renderer{};
  VkQueue queue = VK_NULL_HANDLE;

  bool Start(const char* driver_name) {
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;
    if (vkCreateInstance(&info, nullptr, &instance) != VK_SUCCESS) return false;
    uint32_t count = 0;
    if (vkEnumeratePhysicalDevices(instance, &count, nullptr) != VK_SUCCESS || !count) return false;
    std::vector<VkPhysicalDevice> devices(count);
    if (vkEnumeratePhysicalDevices(instance, &count, devices.data()) != VK_SUCCESS) return false;
    for (VkPhysicalDevice device : devices) {
      VkPhysicalDeviceProperties properties;
      vkGetPhysicalDeviceProperties(device, &properties);
      if (!renderer.physical || properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
        renderer.physical = device;
    }
    if (!renderer.physical) return false;
    VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &driver};
    vkGetPhysicalDeviceProperties2(renderer.physical, &props);
    fprintf(stderr, "Device %s driver %s %s\n", props.properties.deviceName, driver.driverName, driver.driverInfo);

    if (std::string_view(driver.driverName) != driver_name) return false;
    VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    v13.dynamicRendering = v13.shaderDemoteToHelperInvocation = VK_TRUE;
    VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &v13};
    v12.runtimeDescriptorArray = v12.descriptorBindingPartiallyBound =
        v12.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
    v12.descriptorBindingUpdateUnusedWhilePending = v12.samplerMirrorClampToEdge = VK_TRUE;
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v12};
    features.features.samplerAnisotropy = features.features.textureCompressionBC = VK_TRUE;
    features.features.shaderSampledImageArrayDynamicIndexing = VK_TRUE;
    const float priority = 1;
    VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue_info.queueCount = 1;
    queue_info.pQueuePriorities = &priority;
    VkDeviceCreateInfo create{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &features};
    create.queueCreateInfoCount = 1;
    create.pQueueCreateInfos = &queue_info;
    const char* ext = "VK_EXT_external_memory_metal";
    create.enabledExtensionCount = 1;
    create.ppEnabledExtensionNames = &ext;
    VkResult created = vkCreateDevice(renderer.physical, &create, nullptr, &renderer.device);
    if (created != VK_SUCCESS) {
      fprintf(stderr, "CreateDevice failed %d\n", created);
      return false;
    }
    vkGetDeviceQueue(renderer.device, 0, 0, &queue);
    renderer.functions = vkGetInstanceProcAddr;

    renderer.instance = instance;
    renderer.submit = [this](const VkSubmitInfo& info, VkFence fence) { return vkQueueSubmit(queue, 1, &info, fence); };
    return true;
  }
  ~Device() {
    if (renderer.device) vkDestroyDevice(renderer.device, nullptr);
    if (instance) vkDestroyInstance(instance, nullptr);
  }
};

// The presenter owns its mailbox textures. Share a Vulkan allocation with Metal
// and blit into the current mailbox after the Vulkan queue has finished.
struct Surface {
  VkDevice dev{};
  VkDeviceMemory memory{};
  VkImage image{};
  VkImageView view{};
  id<MTLTexture> texture = nil;
  id<MTLCommandQueue> queue = nil;
  bool used = false;
  ~Surface() {
    if (dev) {
      texture = nil;
      queue = nil;
      vkDeviceWaitIdle(dev);
      vkDestroyImageView(dev, view, nullptr);
      vkDestroyImage(dev, image, nullptr);
      vkFreeMemory(dev, memory, nullptr);
    }
  }
  static constexpr auto format = VK_FORMAT_R8G8B8A8_UNORM;
  bool Create(Device& device, u32 w, u32 h) {
    dev = device.renderer.device;
    auto type = VK_EXTERNAL_MEMORY_HANDLE_TYPE_MTLHEAP_BIT_EXT;
    VkExternalMemoryImageCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, nullptr, type};
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &ext};
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {w, h, 1};
    info.mipLevels = info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
#define CHECK(f)                              \
  do {                                        \
    auto rc = (f);                            \
    if (rc) {                                 \
      fprintf(stderr, #f " failed %d\n", rc); \
      return false;                           \
    }                                         \
  } while (0)
    CHECK(vkCreateImage(dev, &info, nullptr, &image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(dev, image, &req);
    auto mask = req.memoryTypeBits;
    if (!mask) return false;
    VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, nullptr, image};
    VkExportMemoryAllocateInfo imp{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO, &dedicated, type};
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &imp, req.size,
                               uint32_t(std::countr_zero(mask))};
    CHECK(vkAllocateMemory(dev, &alloc, nullptr, &memory));
    CHECK(vkBindImageMemory(dev, image, memory, 0));
    auto get = (PFN_vkGetMemoryMetalHandleEXT)vkGetDeviceProcAddr(dev, "vkGetMemoryMetalHandleEXT");
    if (!get) return false;
    VkMemoryGetMetalHandleInfoEXT handle{VK_STRUCTURE_TYPE_MEMORY_GET_METAL_HANDLE_INFO_EXT, nullptr, memory, type};
    void* ptr = nullptr;
    CHECK(get(dev, &handle, &ptr));
    if (!ptr) return false;
    id<MTLHeap> heap = (__bridge id<MTLHeap>)ptr;
    auto desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                   width:w
                                                                  height:h
                                                               mipmapped:NO];
    desc.storageMode = heap.storageMode;
    desc.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    texture = [heap newTextureWithDescriptor:desc offset:0];
    queue = [heap.device newCommandQueue];
    if (!texture || !queue) return false;
    VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    v.image = image;
    v.viewType = VK_IMAGE_VIEW_TYPE_2D;
    v.format = format;
    v.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    CHECK(vkCreateImageView(dev, &v, nullptr, &view));
#undef CHECK
    return true;
  }
};

// Use the SDK for guest memory, interrupts, scheduling and window output.
// Direct reads the guest command ring itself, just as on Windows.
class DirectCommandProcessor final : public CommandProcessor,
                                     public CommandReader::Host,
                                     public IPhysicalWriteListener {
  Device device;
  Surface surfaces[2];
  uint32_t front = 0;
  std::filesystem::path warmup;
  std::unique_ptr<ShaderStore> store;
  std::unique_ptr<Renderer> renderer;
  std::unique_ptr<CommandReader> reader;
  // A bit per 4 KiB guest page, with a summary bit per word to skip clean pages.
  static constexpr uint32_t kPages = kMemorySize >> 12;
  std::array<std::atomic<uint64_t>, kPages / 64> dirty{};
  std::array<std::atomic<uint64_t>, kPages / 4096> groups{};
  std::unordered_map<uint64_t, int> reads;
  ScopeGuard listener;

 public:
  using CommandProcessor::CommandProcessor;
  bool Start(const char* driver_name) {
    if (!device.Start(driver_name)) return false;
    auto* base = GetPhysicalForWrite<uint8_t>(physical_memory_, 0, kMemorySize);
    if (!base) return false;
    auto path = getenv("RINKSIDE_PROFILE");
    if (!path || !*path) path = getenv("RINKSIDE_SETTINGS_ROOT");
    if (!path || !*path) return false;
    store = std::make_unique<ShaderStore>(std::filesystem::path(path) / "direct_shaders",
                                          [](auto& s, bool pixel, auto& err) {
                                            return CompileGlsl(s, pixel ? GlslStage::kPixel : GlslStage::kVertex, err);
                                          });
    RendererHost host;
    listener = write_watch_.AddWriteListener(*this);
    host.watch = [this](u32 a, u32 n, bool) { write_watch_.WatchPhysicalWrites({a, n}); };
    // The CPU compresses each equipment composite after the guest fence.
    // Successive helmets, gloves and pads reuse the same target. Never return
    // the previous player's pixels. Screen-sized effects stay on the GPU.
    host.cpu_reads = [this](u32 address, u32 bytes) {
      if (bytes == 512 * 1024 || bytes == 1024 * 1024 || bytes == 2 * 1024 * 1024 || bytes == 4 * 1024 * 1024)
        return true;
      return bytes < 1024 * 1024 && ++reads[uint64_t(address) << 32 | bytes] <= 2;
    };
    renderer = std::make_unique<Renderer>(
        device.renderer, [this](auto& s, bool pixel, auto& err) { return store->Get(s, pixel, err); }, host);
    auto scale = getenv("REX_GPU_RESOLUTION_SCALE_X");
    renderer->settings.scale_halves = scale && atoi(scale) == 2 ? 4 : 2;
    renderer->settings.soft_shadows = true;
    // Allocate up front so the factory can revert to Metal on unsupported drivers.
    for (auto& surface : surfaces) {
      if (!surface.Create(device, 640 * renderer->settings.scale_halves, 360 * renderer->settings.scale_halves))
        return false;
    }
    if (!renderer->ok()) return false;
    warmup = std::filesystem::path(path) / "direct_shaders" /
             (renderer->settings.scale_halves == 4 ? "pipelines-1440-v1.txt" : "pipelines-720-v1.txt");
    auto queued = renderer->WarmPipelines(*store, warmup);
    fprintf(stderr, "Direct warmup queued %zu pipelines\n", queued);
    reader = std::make_unique<CommandReader>(base, renderer.get(), register_file_->values, this);
    renderer->before_submit = [this] { SwapFrame(); };
    fprintf(stderr, "Live direct ready %up\n", renderer->settings.scale_halves * 360);
    return renderer->ok();
  }
  bool Initialize() override {
    auto thread = guest_interrupts_.StartHostThread("GPU Commands", [this](const std::stop_token&) {
      worker_thread_id_ = std::this_thread::get_id();
      while (worker_running_) {
        RunPendingFns();
        u32 end = write_ptr_index_.load();
        if (end == 0xBAADF00D || end == read_ptr_index_) {
          rex::platform::Wait(write_ptr_index_event_.get(), true, std::chrono::milliseconds(5));
          continue;
        }
        @autoreleasepool {
          Resumed();
          reader->RunRing(primary_buffer_ptr_, primary_buffer_size_ / 4, read_ptr_index_, end);
          read_ptr_index_ = end;
          if (read_ptr_writeback_ptr_)
            (void)physical_memory_.StoreRelease32(read_ptr_writeback_ptr_ & kPhysicalAddressMask, end);
        }
      }
      RunPendingFns();
      // Finish a partial command buffer if the game quit between swaps. Keep the
      // Vulkan pools and resources alive until the queue has drained.
      @autoreleasepool {
        renderer->Submit();
        vkDeviceWaitIdle(device.renderer.device);
        listener = ScopeGuard{};
        reader.reset();
        if (renderer->ok()) renderer->SaveWarmup(warmup);
        renderer.reset();
      }
    });
    if (!thread) return false;
    worker_thread_ = std::move(*thread);
    return true;
  }
  void Interrupt(u32 processors) override {
    for (u32 i = 0; i < 6; i++)
      if (processors & (1u << i)) graphics_system_->DispatchInterruptCallback(1, i);
  }
  bool Wait(u32) override {
    std::this_thread::yield();
    return worker_running_;
  }
  u32 FrameCounter() override { return counter_; }
  void Resumed() override {
    renderer->NewCommands();
    for (unsigned group = 0; group < groups.size(); ++group) {
      if (!groups[group].load()) continue;
      for (auto words = groups[group].exchange(0); words; words &= words - 1) {
        unsigned i = group * 64 + std::countr_zero(words);
        for (auto bits = dirty[i].exchange(0); bits; bits &= bits - 1)
          renderer->MemoryWritten((i * 64 + std::countr_zero(bits)) << 12, 4096);
      }
    }
  }
  PhysicalRange OnPhysicalWrite(PhysicalRange range, bool) override {
    for (uint64_t i = range.address >> 12; i < ((uint64_t(range.address) + range.length + 4095) >> 12) && i < kPages;
         i++) {
      dirty[i >> 6].fetch_or(1ull << (i & 63));
      groups[i >> 12].fetch_or(1ull << ((i >> 6) & 63));
    }
    return range;
  }
  void InvalidateGPUMemory() override {
    if (renderer) renderer->MemoryWritten(0, kMemorySize);
  }
  void SwapFrame() {
    u32 w = renderer->settings.scale_halves * 640, h = renderer->settings.scale_halves * 360;
    ++counter_;
    bool shown = false;
    if (auto* p = graphics_system_->GetHostPresenter())
      p->RefreshGuestOutput(w, h, 16, 9, [&](rex::gpu::Presenter::GuestOutputRefreshContext& context) {
        auto tex = static_cast<rex::ui::metal::MetalGuestOutputRefreshContext&>(context).target_texture();
        auto& current = surfaces[front];
        renderer->Present(current.image, current.view, current.format, w, h, current.used, reader->gamma());
        current.used = true;
        // The CPU has prepared this frame while the GPU drew the previous one.
        // Hand the completed image to the Mac presenter while the next renders.
        auto& ready = surfaces[front ^ 1];
        front ^= 1;
        if (vkQueueWaitIdle(device.queue) != VK_SUCCESS) return false;
        renderer->Submit();
        if (!ready.used) return false;
        shown = true;
        id<MTLTexture> output = (__bridge id<MTLTexture>)tex;
        id<MTLCommandBuffer> cmd = [ready.queue commandBuffer];
        auto pass = [cmd blitCommandEncoder];
        [pass copyFromTexture:ready.texture toTexture:output];
        [pass endEncoding];
        [cmd commit];
        [cmd waitUntilCompleted];
        shown = shown && cmd.status == MTLCommandBufferStatusCompleted;
        return shown;
      });
    graphics_system_->NotifySwap();
    auto c = renderer->counts();
    if (c.frames < 5 || c.frames % 120 == 0)
      fprintf(stderr, "IssueSwap #%u shown=%d draws=%llu missed=%llu bad=%llu ok=%d\n", unsigned(c.frames), shown,
              c.draws, c.left_out, reader->malformed(), renderer->ok());
  }
  // Required by the SDK. The native packet decoder never runs on this worker.
  void IssueSwap(u32, u32, u32) override {}
  bool SetupContext() override { return true; }
  void ShutdownContext() override {}
  rex::gpu::Shader* LoadShader(rex::xenos::ShaderType, u32, const u32*, u32) override { return nullptr; }
  bool IssueDraw(rex::xenos::PrimitiveType, u32, IndexBuffer*, bool) override { return true; }
  bool IssueCopy() override { return true; }
};
}  // namespace

std::unique_ptr<CommandProcessor> TryDirect(XenosGraphicsDriverBase* parent, const TitleInfo& info,
                                            IPhysicalMemory& memory, IPhysicalWriteWatch& watch,
                                            IGuestInterrupts& interrupts) {
  const char* driver = getenv("RINKSIDE_MAC_DIRECT");
  if (!driver || !*driver) return {};
  auto cp = std::make_unique<DirectCommandProcessor>(parent, info, memory, watch, interrupts);
  if (cp->Start(driver)) return cp;
  fprintf(stderr, "Direct could not start with %s. Using native Metal.\n", driver);
  return {};
}
}  // namespace rex::gpu::metal
