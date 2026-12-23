// NHL_VK_DEPTH_FORWARD_CHECK=1: counts the samples of a depth render target that
// don't hold the single value forward_constant_depth_clears expects there.
#version 460
#extension GL_EXT_samplerless_texture_functions : require
#ifdef MULTISAMPLED
layout(set = 1, binding = 0) uniform texture2DMS source_depth;
layout(set = 1, binding = 1) uniform utexture2DMS source_stencil;
#else
layout(set = 1, binding = 0) uniform texture2D source_depth;
layout(set = 1, binding = 1) uniform utexture2D source_stencil;
#endif
layout(set = 0, binding = 0, std430) buffer Counters { uint compared; uint different; } counters;
layout(push_constant) uniform Constants {
  ivec2 origin;
  ivec2 size;
  float depth;  // Negative: only the stencil is known.
  uint stencil;
  int sample_count;
} constants;
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
void main() {
  ivec2 p = ivec2(gl_GlobalInvocationID.xy);
  if (any(greaterThanEqual(p, constants.size))) {
    return;
  }
  p += constants.origin;
  uint different = 0u;
  for (int i = 0; i < constants.sample_count; ++i) {
    bool same = texelFetch(source_stencil, p, i).r == constants.stencil &&
                (constants.depth < 0.0 || texelFetch(source_depth, p, i).r == constants.depth);
    different += uint(!same);
  }
  atomicAdd(counters.compared, uint(constants.sample_count));
  if (different != 0u) {
    atomicAdd(counters.different, different);
  }
}
