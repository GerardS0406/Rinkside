// Offscreen FSI and shared-memory bring-up probe. No renderer or WSI dependency.
// All Vulkan entry points come directly from mesa-switch's static library.
#include <switch.h>
#include <vulkan/vulkan.h>

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include "vertex.h"
#include "pixel.h"
#include "sample.h"
#include "unlocked.h"

namespace {
constexpr VkDeviceSize kSharedSize = 512ull << 20;
constexpr uint32_t kWidth = 256, kHeight = 256, kDraws = 64;
FILE* g_screen = nullptr;
FILE* g_log = nullptr;
int g_failures = 0;
bool g_running = true;
PadState g_pad;

bool Pump() {
  if (!g_running) return false;
  g_running = appletMainLoop();
  padUpdate(&g_pad);
  if (padGetButtonsDown(&g_pad) & HidNpadButton_Plus) g_running = false;
  consoleUpdate(nullptr);
  return g_running;
}

void Log(const char* format, ...) {
  char text[2048];
  va_list args;
  va_start(args, format);
  vsnprintf(text, sizeof(text), format, args);
  va_end(args);
  // stdout is nxlink after redirection; g_screen preserves the console fd.
  fputs(text, stdout);
  fflush(stdout);
  if (g_screen) { fputs(text, g_screen); fflush(g_screen); }
  if (g_log) { fputs(text, g_log); fflush(g_log); }
  consoleUpdate(nullptr);
}

bool Check(bool pass, const char* what) {
  Log("%s: %s\n", pass ? "PASS" : "FAIL", what);
  if (!pass) ++g_failures;
  return pass;
}

bool VkOK(VkResult r, const char* what) {
  Log("%s: %s (VkResult %d)\n", r == VK_SUCCESS ? "PASS" : "FAIL", what, int(r));
  if (r != VK_SUCCESS) ++g_failures;
  return r == VK_SUCCESS;
}

double Seconds() { return double(armGetSystemTick()) / double(armGetSystemTickFreq()); }

struct Context {
  VkPhysicalDevice physical = VK_NULL_HANDLE;
  VkDevice device = VK_NULL_HANDLE;
  VkQueue queue = VK_NULL_HANDLE, sparse_queue = VK_NULL_HANDLE;
  uint32_t family = 0, sparse_family = UINT32_MAX;
  uint32_t timestamp_bits = 0;
  VkPhysicalDeviceProperties properties{};
  VkPhysicalDeviceMemoryProperties memory{};
  VkPhysicalDeviceFeatures features{};
  bool interlock = false, pixel = false;
};

uint32_t MemoryType(const Context& c, uint32_t bits, VkMemoryPropertyFlags required,
                    VkMemoryPropertyFlags preferred) {
  for (int pass = 0; pass < 2; ++pass) {
    for (uint32_t i = 0; i < c.memory.memoryTypeCount; ++i) {
      auto flags = c.memory.memoryTypes[i].propertyFlags;
      if ((bits & (1u << i)) && (flags & required) == required &&
          (pass || (flags & preferred) == preferred)) return i;
    }
  }
  return UINT32_MAX;
}

struct Buffer {
  VkDevice device;
  VkBuffer buffer = VK_NULL_HANDLE;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  void* mapped = nullptr;
  explicit Buffer(VkDevice d) : device(d) {}
  ~Buffer() {
    if (mapped) vkUnmapMemory(device, memory);
    if (buffer) vkDestroyBuffer(device, buffer, nullptr);
    if (memory) vkFreeMemory(device, memory, nullptr);
  }
};

bool MakeBuffer(Context& c, Buffer& b, VkDeviceSize size, bool host, bool sparse = false) {
  VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  bi.size = size;
  bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
             VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
  if (sparse) bi.flags = VK_BUFFER_CREATE_SPARSE_BINDING_BIT | VK_BUFFER_CREATE_SPARSE_RESIDENCY_BIT;
  if (!VkOK(vkCreateBuffer(c.device, &bi, nullptr, &b.buffer), "create buffer")) return false;
  VkMemoryRequirements req{};
  vkGetBufferMemoryRequirements(c.device, b.buffer, &req);
  uint32_t type = MemoryType(c, req.memoryTypeBits, host ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT : 0,
                            host ? VK_MEMORY_PROPERTY_HOST_COHERENT_BIT : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  if (!Check(type != UINT32_MAX, "compatible memory type")) return false;
  Log("  requirement size=%llu alignment=%llu type=%u flags=0x%x\n",
      (unsigned long long)req.size, (unsigned long long)req.alignment, type,
      c.memory.memoryTypes[type].propertyFlags);
  if (!host && !(c.memory.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
    Log("  NOTE: fallback memory is not device-local; backend requires device-local\n");
  VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  ai.allocationSize = sparse ? req.alignment : req.size;
  ai.memoryTypeIndex = type;
  if (!VkOK(vkAllocateMemory(c.device, &ai, nullptr, &b.memory), "allocate buffer memory")) return false;
  if (sparse) {
    VkSparseMemoryBind page{};
    page.size = req.alignment;
    page.memory = b.memory;
    VkSparseBufferMemoryBindInfo buffer_bind{b.buffer, 1, &page};
    VkBindSparseInfo bind{VK_STRUCTURE_TYPE_BIND_SPARSE_INFO};
    bind.bufferBindCount = 1;
    bind.pBufferBinds = &buffer_bind;
    if (!VkOK(vkQueueBindSparse(c.sparse_queue, 1, &bind, VK_NULL_HANDLE), "bind one sparse page")) return false;
    return VkOK(vkQueueWaitIdle(c.sparse_queue), "wait sparse bind");
  }
  if (!VkOK(vkBindBufferMemory(c.device, b.buffer, b.memory, 0), "bind buffer memory")) return false;
  if (host && !VkOK(vkMapMemory(c.device, b.memory, 0, VK_WHOLE_SIZE, 0, &b.mapped), "map counts")) return false;
  return true;
}

// Own everything before the first fallible call so partial setup is cleaned up.
struct RenderResources {
  VkDevice d;
  VkRenderPass pass = VK_NULL_HANDLE;
  VkFramebuffer framebuffer = VK_NULL_HANDLE;
  VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
  VkDescriptorPool descriptors = VK_NULL_HANDLE;
  VkPipelineLayout layout = VK_NULL_HANDLE;
  VkShaderModule vertex = VK_NULL_HANDLE, fragment = VK_NULL_HANDLE;
  VkPipeline pipeline = VK_NULL_HANDLE;
  VkCommandPool commands = VK_NULL_HANDLE;
  VkQueryPool queries = VK_NULL_HANDLE;
  explicit RenderResources(VkDevice device) : d(device) {}
  ~RenderResources() {
    if (queries) vkDestroyQueryPool(d, queries, nullptr);
    if (commands) vkDestroyCommandPool(d, commands, nullptr);
    if (pipeline) vkDestroyPipeline(d, pipeline, nullptr);
    if (fragment) vkDestroyShaderModule(d, fragment, nullptr);
    if (vertex) vkDestroyShaderModule(d, vertex, nullptr);
    if (layout) vkDestroyPipelineLayout(d, layout, nullptr);
    if (descriptors) vkDestroyDescriptorPool(d, descriptors, nullptr);
    if (set_layout) vkDestroyDescriptorSetLayout(d, set_layout, nullptr);
    if (framebuffer) vkDestroyFramebuffer(d, framebuffer, nullptr);
    if (pass) vkDestroyRenderPass(d, pass, nullptr);
  }
};

bool Render(Context& c, bool locked) {
  Log("\n--- %s increment: 64 overlapping triangles, 256x256 ---\n", locked ? "Interlocked" : "UNLOCKED control");
  Buffer counts(c.device);
  if (!MakeBuffer(c, counts, kWidth * kHeight * sizeof(uint32_t), true)) return false;
  RenderResources r(c.device);
  VkSubpassDescription subpass{};
  subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
  VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
  rp.subpassCount = 1;
  rp.pSubpasses = &subpass;
  if (!VkOK(vkCreateRenderPass(c.device, &rp, nullptr, &r.pass), "attachmentless render pass")) return false;
  VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
  fb.renderPass = r.pass;
  fb.width = kWidth; fb.height = kHeight; fb.layers = 1;
  if (!VkOK(vkCreateFramebuffer(c.device, &fb, nullptr, &r.framebuffer), "256x256 framebuffer")) return false;
  VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
  VkDescriptorSetLayoutCreateInfo sl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  sl.bindingCount = 1; sl.pBindings = &binding;
  if (!VkOK(vkCreateDescriptorSetLayout(c.device, &sl, nullptr, &r.set_layout), "SSBO layout")) return false;
  VkDescriptorPoolSize pool_size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1};
  VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  dp.maxSets = 1; dp.poolSizeCount = 1; dp.pPoolSizes = &pool_size;
  if (!VkOK(vkCreateDescriptorPool(c.device, &dp, nullptr, &r.descriptors), "descriptor pool")) return false;
  VkDescriptorSetAllocateInfo ds{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  ds.descriptorPool = r.descriptors; ds.descriptorSetCount = 1; ds.pSetLayouts = &r.set_layout;
  VkDescriptorSet set = VK_NULL_HANDLE;
  if (!VkOK(vkAllocateDescriptorSets(c.device, &ds, &set), "descriptor set")) return false;
  VkDescriptorBufferInfo buffer_info{counts.buffer, 0, kWidth * kHeight * sizeof(uint32_t)};
  VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
  write.dstSet = set; write.descriptorCount = 1; write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
  write.pBufferInfo = &buffer_info;
  vkUpdateDescriptorSets(c.device, 1, &write, 0, nullptr);
  VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  pl.setLayoutCount = 1; pl.pSetLayouts = &r.set_layout;
  if (!VkOK(vkCreatePipelineLayout(c.device, &pl, nullptr, &r.layout), "pipeline layout")) return false;
  VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  sm.codeSize = sizeof(k_vertex); sm.pCode = k_vertex;
  if (!VkOK(vkCreateShaderModule(c.device, &sm, nullptr, &r.vertex), "vertex shader")) return false;
  sm.pCode = !locked ? k_unlocked : c.pixel ? k_pixel : k_sample;
  sm.codeSize = !locked ? sizeof(k_unlocked) : c.pixel ? sizeof(k_pixel) : sizeof(k_sample);
  if (!VkOK(vkCreateShaderModule(c.device, &sm, nullptr, &r.fragment), "fragment shader")) return false;
  VkPipelineShaderStageCreateInfo stages[2]{};
  for (auto& s : stages) { s.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO; s.pName = "main"; }
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT; stages[0].module = r.vertex;
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module = r.fragment;
  VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkViewport viewport{0, 0, float(kWidth), float(kHeight), 0, 1};
  VkRect2D scissor{{0, 0}, {kWidth, kHeight}};
  VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  vp.viewportCount = 1; vp.pViewports = &viewport; vp.scissorCount = 1; vp.pScissors = &scissor;
  VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.lineWidth = 1;
  VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  gp.stageCount = 2; gp.pStages = stages; gp.pVertexInputState = &vi;
  gp.pInputAssemblyState = &ia; gp.pViewportState = &vp; gp.pRasterizationState = &rs;
  gp.pMultisampleState = &ms; gp.pColorBlendState = &cb; gp.layout = r.layout; gp.renderPass = r.pass;
  if (!VkOK(vkCreateGraphicsPipelines(c.device, VK_NULL_HANDLE, 1, &gp, nullptr, &r.pipeline), "graphics pipeline")) return false;
  VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  cp.queueFamilyIndex = c.family;
  if (!VkOK(vkCreateCommandPool(c.device, &cp, nullptr, &r.commands), "command pool")) return false;
  VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  ca.commandPool = r.commands; ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ca.commandBufferCount = 1;
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  if (!VkOK(vkAllocateCommandBuffers(c.device, &ca, &cmd), "command buffer")) return false;
  if (locked && c.timestamp_bits) {
    VkQueryPoolCreateInfo qp{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qp.queryType = VK_QUERY_TYPE_TIMESTAMP; qp.queryCount = 2;
    VkResult qr = vkCreateQueryPool(c.device, &qp, nullptr, &r.queries);
    Log("Timestamp query creation: %d (CPU fallback if unavailable)\n", int(qr));
  }
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  if (!VkOK(vkBeginCommandBuffer(cmd, &begin), "begin commands")) return false;
  vkCmdFillBuffer(cmd, counts.buffer, 0, VK_WHOLE_SIZE, 0);
  VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
  barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
  if (r.queries) {
    vkCmdResetQueryPool(cmd, r.queries, 0, 2);
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, r.queries, 0);
  }
  VkRenderPassBeginInfo rb{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
  rb.renderPass = r.pass; rb.framebuffer = r.framebuffer; rb.renderArea = scissor;
  vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, r.pipeline);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, r.layout, 0, 1, &set, 0, nullptr);
  vkCmdDraw(cmd, 3, kDraws, 0, 0);
  vkCmdEndRenderPass(cmd);
  if (r.queries) vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, r.queries, 1);
  barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
  barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
  if (!VkOK(vkEndCommandBuffer(cmd), "end commands")) return false;
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submit.commandBufferCount = 1; submit.pCommandBuffers = &cmd;
  double start = Seconds();
  VkResult submitted = vkQueueSubmit(c.queue, 1, &submit, VK_NULL_HANDLE);
  VkResult waited = submitted == VK_SUCCESS ? vkQueueWaitIdle(c.queue) : submitted;
  double cpu_ms = (Seconds() - start) * 1000;
  if (!VkOK(submitted, "submit render") || !VkOK(waited, "wait render")) return false;
  Log("CPU submit+wait: %.3f ms (includes clear and barriers)\n", cpu_ms);
  if (r.queries) {
    uint64_t ticks[2]{};
    VkResult qr = vkGetQueryPoolResults(c.device, r.queries, 0, 2, sizeof(ticks), ticks, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
    if (qr == VK_SUCCESS) {
      uint64_t mask = c.timestamp_bits >= 64 ? UINT64_MAX : (1ull << c.timestamp_bits) - 1;
      Log("GPU interlocked pass: %.3f ms\n", double((ticks[1] - ticks[0]) & mask) * c.properties.limits.timestampPeriod / 1e6);
    } else Log("Timestamp read unavailable: %d; use CPU time\n", int(qr));
  }
  // Whole allocation avoids nonCoherentAtomSize rounding and works for either type.
  VkMappedMemoryRange range{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
  range.memory = counts.memory; range.size = VK_WHOLE_SIZE;
  if (!VkOK(vkInvalidateMappedMemoryRanges(c.device, 1, &range), "invalidate readback")) return false;
  auto* values = static_cast<const uint32_t*>(counts.mapped);
  uint32_t wrong = 0, low = UINT32_MAX, high = 0;
  for (uint32_t i = 0; i < kWidth * kHeight; ++i) {
    wrong += values[i] != kDraws;
    low = std::min(low, values[i]); high = std::max(high, values[i]);
  }
  Log("%s: wrong=%u/%u, expected=%u, min=%u max=%u\n", locked ? "Interlocked" : "Unlocked", wrong, kWidth * kHeight, kDraws, low, high);
  if (locked) return Check(wrong == 0, "every interlocked pixel equals 64");
  Log(wrong ? "Control exhibited races as expected.\n" : "Control showed no races: inconclusive negative control on this driver.\n");
  return true;
}

void ProbeDevice(VkPhysicalDevice physical) {
  Context c;
  c.physical = physical;
  vkGetPhysicalDeviceProperties(physical, &c.properties);
  vkGetPhysicalDeviceMemoryProperties(physical, &c.memory);
  const auto& p = c.properties;
  const auto& l = p.limits;
  Log("\n=== Device: %s ===\nAPI %u.%u.%u driver 0x%08x (%u.%u.%u generic encoding) vendor=%04x device=%04x\n",
      p.deviceName, VK_VERSION_MAJOR(p.apiVersion), VK_VERSION_MINOR(p.apiVersion), VK_VERSION_PATCH(p.apiVersion),
      p.driverVersion, VK_VERSION_MAJOR(p.driverVersion), VK_VERSION_MINOR(p.driverVersion), VK_VERSION_PATCH(p.driverVersion), p.vendorID, p.deviceID);
  uint32_t extension_count = 0;
  if (!VkOK(vkEnumerateDeviceExtensionProperties(physical, nullptr, &extension_count, nullptr), "extension count")) return;
  std::vector<VkExtensionProperties> extensions;
  VkResult er;
  do {
    extensions.resize(extension_count);
    er = vkEnumerateDeviceExtensionProperties(physical, nullptr, &extension_count, extensions.data());
    if (er == VK_INCOMPLETE) vkEnumerateDeviceExtensionProperties(physical, nullptr, &extension_count, nullptr);
  } while (er == VK_INCOMPLETE);
  if (!VkOK(er, "enumerate extensions")) return;
  extensions.resize(extension_count);
  bool interlock_extension = false;
  for (const auto& e : extensions) {
    Log("  %s spec=%u\n", e.extensionName, e.specVersion);
    interlock_extension |= strcmp(e.extensionName, VK_EXT_FRAGMENT_SHADER_INTERLOCK_EXTENSION_NAME) == 0;
  }
  VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT interlock{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT};
  VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
  if (interlock_extension) f2.pNext = &interlock;
  vkGetPhysicalDeviceFeatures2(physical, &f2);
  c.features = f2.features;
#define REQUIRE_FEATURE(name) Check(c.features.name != 0, #name)
  REQUIRE_FEATURE(fragmentStoresAndAtomics);
  REQUIRE_FEATURE(vertexPipelineStoresAndAtomics);
  REQUIRE_FEATURE(sampleRateShading);
  REQUIRE_FEATURE(independentBlend);
  REQUIRE_FEATURE(geometryShader);
  REQUIRE_FEATURE(fillModeNonSolid);
#undef REQUIRE_FEATURE
  Check(l.standardSampleLocations != 0, "standardSampleLocations");
  Check(interlock_extension, "VK_EXT_fragment_shader_interlock");
  Log("fragmentShaderPixelInterlock=%u fragmentShaderSampleInterlock=%u\n", interlock.fragmentShaderPixelInterlock, interlock.fragmentShaderSampleInterlock);
  c.pixel = interlock.fragmentShaderPixelInterlock;
  c.interlock = c.pixel || interlock.fragmentShaderSampleInterlock;
  Check(c.interlock, "pixel or sample interlock");
  Log("maxStorageBufferRange=%u maxPerStageDescriptorStorageBuffers=%u\nmaxBoundDescriptorSets=%u maxComputeWorkGroupInvocations=%u maxImageDimension2D=%u\n",
      l.maxStorageBufferRange, l.maxPerStageDescriptorStorageBuffers, l.maxBoundDescriptorSets, l.maxComputeWorkGroupInvocations, l.maxImageDimension2D);
  Log("framebuffer sample masks: color=0x%x depth=0x%x stencil=0x%x noAttachments=0x%x\n",
      l.framebufferColorSampleCounts, l.framebufferDepthSampleCounts, l.framebufferStencilSampleCounts, l.framebufferNoAttachmentsSampleCounts);
  Log("timestampPeriod=%.3f ns timestampComputeAndGraphics=%u\n", l.timestampPeriod, l.timestampComputeAndGraphics);
  // Match SpirvShaderTranslator::GetSharedMemoryStorageBufferCountLog2:
  // 512 MiB -> one binding, 256 MiB -> two, otherwise four (128 MiB each).
  uint32_t shared_bindings = l.maxStorageBufferRange >= kSharedSize ? 1 :
                             l.maxStorageBufferRange >= kSharedSize / 2 ? 2 : 4;
  Check(l.maxStorageBufferRange >= kSharedSize / shared_bindings, "shared-memory descriptor range fits backend split");
  Log("Shared-memory SSBO bindings=%u; FSI also needs one EDRAM SSBO\n", shared_bindings);
  Check(shared_bindings < l.maxPerStageDescriptorStorageBuffers, "FSI storage descriptor budget (shared bindings < per-stage limit)");
  for (uint32_t i = 0; i < c.memory.memoryHeapCount; ++i)
    Log("heap %u: %llu MiB flags=0x%x\n", i, (unsigned long long)(c.memory.memoryHeaps[i].size >> 20), c.memory.memoryHeaps[i].flags);
  for (uint32_t i = 0; i < c.memory.memoryTypeCount; ++i)
    Log("memory type %u: heap=%u flags=0x%x\n", i, c.memory.memoryTypes[i].heapIndex, c.memory.memoryTypes[i].propertyFlags);
  Log("sparseBinding=%u sparseResidencyBuffer=%u sparseAddressSpaceSize=%llu\n", c.features.sparseBinding, c.features.sparseResidencyBuffer, (unsigned long long)l.sparseAddressSpaceSize);
  uint32_t queue_count = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(physical, &queue_count, nullptr);
  std::vector<VkQueueFamilyProperties> queues(queue_count);
  vkGetPhysicalDeviceQueueFamilyProperties(physical, &queue_count, queues.data());
  bool graphics = false;
  for (uint32_t i = 0; i < queue_count; ++i) {
    Log("queue %u: count=%u flags=0x%x timestampValidBits=%u\n", i, queues[i].queueCount, queues[i].queueFlags, queues[i].timestampValidBits);
    if (!queues[i].queueCount) continue;
    if (!graphics && (queues[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
      c.family = i; c.timestamp_bits = queues[i].timestampValidBits; graphics = true;
    }
    if (queues[i].queueFlags & VK_QUEUE_SPARSE_BINDING_BIT) c.sparse_family = i;
  }
  if (!Check(graphics, "graphics queue")) return;
  bool sparse = c.features.sparseBinding && c.features.sparseResidencyBuffer && c.sparse_family != UINT32_MAX;
  float priority = 1;
  VkDeviceQueueCreateInfo qci[2]{};
  qci[0].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
  qci[0].queueFamilyIndex = c.family; qci[0].queueCount = 1; qci[0].pQueuePriorities = &priority;
  qci[1] = qci[0]; qci[1].queueFamilyIndex = c.sparse_family;
  VkPhysicalDeviceFeatures enabled{};
  enabled.fragmentStoresAndAtomics = c.features.fragmentStoresAndAtomics;
  enabled.vertexPipelineStoresAndAtomics = c.features.vertexPipelineStoresAndAtomics;
  enabled.sampleRateShading = c.features.sampleRateShading;
  enabled.independentBlend = c.features.independentBlend;
  enabled.geometryShader = c.features.geometryShader;
  enabled.fillModeNonSolid = c.features.fillModeNonSolid;
  enabled.sparseBinding = sparse;
  enabled.sparseResidencyBuffer = sparse;
  interlock.fragmentShaderShadingRateInterlock = VK_FALSE;
  const char* extension = VK_EXT_FRAGMENT_SHADER_INTERLOCK_EXTENSION_NAME;
  VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  dc.queueCreateInfoCount = sparse && c.sparse_family != c.family ? 2 : 1;
  dc.pQueueCreateInfos = qci; dc.pEnabledFeatures = &enabled;
  if (c.interlock) { dc.pNext = &interlock; dc.enabledExtensionCount = 1; dc.ppEnabledExtensionNames = &extension; }
  if (!VkOK(vkCreateDevice(physical, &dc, nullptr, &c.device), "create device with supported probe features")) return;
  vkGetDeviceQueue(c.device, c.family, 0, &c.queue);
  if (sparse) vkGetDeviceQueue(c.device, c.sparse_family, 0, &c.sparse_queue);
  if (Pump()) {
    Log("\n--- Dense 512 MiB shared-memory allocation ---\n");
    Buffer dense(c.device);
    Check(MakeBuffer(c, dense, kSharedSize, false), "512 MiB dense allocation/bind");
  }
  if (Pump() && sparse) {
    Log("\n--- Sparse 512 MiB virtual buffer, one resident page ---\n");
    Buffer sparse_buffer(c.device);
    Check(MakeBuffer(c, sparse_buffer, kSharedSize, false, true), "sparse allocation/bind one page");
  } else Log("SKIP: sparse test (optional or cancelled)\n");
  if (Pump() && c.features.fragmentStoresAndAtomics) {
    if (c.interlock) Check(Render(c, true), "interlock correctness test completed");
    else Log("FAIL: interlocked render unavailable\n");
    if (Pump()) Render(c, false);
  } else Log("SKIP: render tests (missing fragment stores or cancelled)\n");
  vkDeviceWaitIdle(c.device);
  vkDestroyDevice(c.device, nullptr);
}

void Clocks() {
  Log("Performance mode=%d applet type=%d\n", int(appletGetPerformanceMode()), int(appletGetAppletType()));
  for (auto type : {InfoType_TotalMemorySize, InfoType_UsedMemorySize}) {
    u64 value = 0;
    Result rc = svcGetInfo(&value, type, CUR_PROCESS_HANDLE, 0);
    Log("svcGetInfo(%u): rc=0x%x value=%llu bytes\n", unsigned(type), rc, (unsigned long long)value);
  }
  u32 hz = 0;
  Result rc;
  if (hosversionAtLeast(8, 0, 0)) {
    rc = clkrstInitialize();
    if (R_SUCCEEDED(rc)) {
      ClkrstSession session{};
      rc = clkrstOpenSession(&session, PcvModuleId_CpuBus, 3);
      if (R_SUCCEEDED(rc)) {
        rc = clkrstGetClockRate(&session, &hz);
        clkrstCloseSession(&session);
      }
      clkrstExit();
    }
  } else {
    rc = pcvInitialize();
    if (R_SUCCEEDED(rc)) { rc = pcvGetClockRate(PcvModule_CpuBus, &hz); pcvExit(); }
  }
  Log("CPU clock: rc=0x%x Hz=%u (0 means unavailable; no clock changes requested)\n", rc, hz);
}

void CpuBenchmark() {
  Log("\n=== CPU command-processor micro-benchmark (~3 seconds) ===\n");
  Clocks();
  constexpr size_t words = (64u << 20) / sizeof(uint32_t);
  auto* stream = static_cast<uint32_t*>(malloc(words * sizeof(uint32_t)));
  auto* registers = static_cast<volatile uint32_t*>(calloc(64u << 10, 1));
  if (!Check(stream && registers, "CPU benchmark buffers (64 MiB + 64 KiB)")) {
    free(stream); free(const_cast<uint32_t*>(registers)); return;
  }
  uint32_t rng = 0x12345678;
  for (size_t i = 0; i < words; ++i) {
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    stream[i] = __builtin_bswap32(rng);
  }
  size_t cursor = 0;
  uint32_t hash = 1;
  uint64_t iterations = 0;
  const double start = Seconds();
  double next_pump = 0.1;
  double elapsed;
  do {
    for (uint32_t batch = 0; batch < 16384; ++batch) {
      uint32_t packet = __builtin_bswap32(stream[cursor]);
      uint32_t slot = ((packet >> 8) * 2654435761u) & 16383;
      switch (packet >> 30) {
        case 0: registers[slot] = packet; hash += packet; break;
        case 1: hash ^= registers[slot]; registers[slot] = hash; break;
        case 2: hash = (hash << 7) | (hash >> 25); registers[slot] ^= packet; break;
        case 3: hash += packet ^ registers[(slot + 1) & 16383]; registers[slot] = hash; break;
      }
      cursor = (cursor + 1 + ((packet >> 28) & 3)) & (words - 1);
    }
    iterations += 16384;
    elapsed = Seconds() - start;
    if (elapsed >= next_pump) {
      if (!Pump()) break;
      next_pump = elapsed + 0.1;
    }
  } while (elapsed < 3.0);
  Log("CPU: %.0f iterations/s, %.2f ns/iteration, %llu packets in %.3f s; checksum=%08x cursor=%zu\n",
      double(iterations) / elapsed, elapsed * 1e9 / double(iterations), (unsigned long long)iterations, elapsed, hash, cursor);
  Log("One iteration = BE packet load + branch dispatch + register operation; synthetic, single thread.\n");
  free(stream); free(const_cast<uint32_t*>(registers));
  Clocks();
}
}  // namespace

int main() {
  consoleInit(nullptr);
  int screen_fd = dup(STDOUT_FILENO);
  if (screen_fd >= 0) g_screen = fdopen(screen_fd, "w");
  Result socket_rc = socketInitializeDefault();
  int nxlink = R_SUCCEEDED(socket_rc) ? nxlinkStdio() : -1;
  // Without nxlink stdout already goes to the console. Avoid duplicate output.
  if (nxlink < 0 && g_screen) { fclose(g_screen); g_screen = nullptr; }
  mkdir("sdmc:/switch", 0777);
  mkdir("sdmc:/switch/nhl_probe", 0777);
  g_log = fopen("sdmc:/switch/nhl_probe/probe_log.txt", "a");
  padConfigureInput(1, HidNpadStyleSet_NpadStandard);
  padInitializeDefault(&g_pad);
  Log("\n=== NHL Switch Vulkan/CPU probe v1 ===\nLog: sdmc:/switch/nhl_probe/probe_log.txt\nsocket rc=0x%x nxlink fd=%d\n", socket_rc, nxlink);
  Check(g_log != nullptr, "append SD log");
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.pApplicationName = "NHL probe"; app.apiVersion = VK_API_VERSION_1_1;
  VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  ci.pApplicationInfo = &app;
  VkInstance instance = VK_NULL_HANDLE;
  if (VkOK(vkCreateInstance(&ci, nullptr, &instance), "create Vulkan 1.1 instance (direct static entry point)")) {
    uint32_t count = 0;
    VkResult result = vkEnumeratePhysicalDevices(instance, &count, nullptr);
    if (VkOK(result, "physical device count") && Check(count != 0, "physical device present")) {
      std::vector<VkPhysicalDevice> devices(count);
      result = vkEnumeratePhysicalDevices(instance, &count, devices.data());
      if (VkOK(result, "enumerate physical devices")) {
        for (uint32_t i = 0; i < count && Pump(); ++i) ProbeDevice(devices[i]);
      }
    }
    vkDestroyInstance(instance, nullptr);
  }
  if (Pump()) CpuBenchmark();
  Check(g_running, "probe completed without cancellation");
  Log("\n=== %s: %d failed checks ===\nPress + to exit.\n", g_failures ? "FAIL" : "PASS", g_failures);
  while (Pump()) svcSleepThread(16000000);
  if (g_log) fclose(g_log);
  if (g_screen) fclose(g_screen);
  if (nxlink >= 0) close(nxlink);
  if (R_SUCCEEDED(socket_rc)) socketExit();
  consoleExit(nullptr);
  return g_failures ? 1 : 0;
}
