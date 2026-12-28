#pragma once
#import <Metal/Metal.h>
#include "known_pipelines.h"
#include "shader_converter.h"
#include <map>
#include <tuple>

namespace nhl::direct::metal4 {

struct Stage {
  id<MTLLibrary> library;
  ConvertedShader layout;
};

struct Pipeline {
  id<MTLRenderPipelineState> state;
  const Stage *vertex, *pixel;
};

// One owner per device and render scale. Called on the preparation thread.
class Pipelines {
 public:
  Pipelines(id<MTLDevice> device, float scale);
  const Pipeline& Prepare(const KnownPipeline& key, const KnownPipelines& programs);
  const Pipeline& PrepareDraw(KnownPipeline key, const KnownPipelines& programs);
  size_t size() const { return pipelines_.size(); }
  size_t stages() const { return shaders_.size(); }

 private:
  id<MTLLibrary> Library(NSString* source);
  id<MTLRenderPipelineState> Link(const KnownPipeline& key, id<MTLLibrary> vertex, id<MTLLibrary> pixel);
  const Stage& Get(const ShaderCode& code, const ConvertOptions& options);
  struct Hash {
    size_t operator()(const KnownPipeline& key) const noexcept;
  };
  id<MTL4Compiler> compiler_;
  float scale_;
  using StageKey = std::tuple<uint64_t, ShaderStage, int, uint32_t, uint32_t, uint32_t>;
  std::map<StageKey, Stage> shaders_;
  std::unordered_map<KnownPipeline, Pipeline, Hash> pipelines_;
};
}  // namespace nhl::direct::metal4
