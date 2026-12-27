// Converts the console's shader programs to Vulkan GLSL.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "command_reader.h"

namespace nhl::direct {

enum class TextureKind : uint8_t { k2D, k3D, kCube };

// A texture as one shader uses it. Filters of 3 mean "as the texture's own state says".
struct TextureUse {
  uint8_t slot;  // Fetch constant, 0 to 31.
  TextureKind kind;
  uint8_t mag_filter, min_filter, mip_filter, aniso_filter;
  bool operator==(const TextureUse&) const = default;
};

struct ConvertOptions {
  // Pixel shaders: register that receives the pixel position and facing, or -1.
  int pixel_position_register = -1;
  // Vertex shaders: interpolators the pixel shader reads. Those the shader does not write are output as 0.
  uint32_t extra_outputs = 0;
  // Build a compute shader that runs the same program on given registers and stores its results, for checking.
  // Textures read as 0.
  bool test = false;
};

// Per texture values the shader needs next to the image.
struct TextureParameters {
  float inverse_width, inverse_height, scale;
  uint32_t signs_and_index;  // 2 bits per output component, then from bit 8 the index in the texture table.
};

struct ConvertedShader {
  std::string glsl;
  std::string error;  // Set when the conversion failed.

  // What the parameter block holds, in this order.
  std::vector<uint8_t> vertex_fetches;  // Vertex fetch constants, 0 to 95.
  std::vector<TextureUse> textures;     // Bound in this order.
  bool uses_bools = false;
  std::vector<uint8_t> loops;
  std::vector<uint16_t> constants;      // Relative to the stage's first constant.
  bool all_constants = false;           // Addressed with an index: `constants` is 0 to 255.

  uint32_t outputs = 0;     // Vertex: interpolators written. Pixel: colours written.
  uint32_t inputs = 0;      // Pixel: interpolators it may read.
  uint32_t register_count = 0;
  bool writes_depth = false, can_discard = false, writes_misc = false, has_jumps = false;

  uint32_t ParameterWords() const {
    return uint32_t(4 * (vertex_fetches.size() + textures.size() + (uses_bools ? 2 : 0) + (loops.size() + 3) / 4 +
                         constants.size()));
  }
};

ConvertedShader ConvertShader(const ShaderCode& code, const ConvertOptions& options);

// Writes the parameter block for the current registers. `textures` has one entry per used texture.
void FillParameters(const ConvertedShader& shader, ShaderStage stage, const uint32_t* registers,
                    const TextureParameters* textures, uint32_t* out);

}  // namespace nhl::direct
