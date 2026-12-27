# Direct renderer (`shared/renderer/direct/`)

Our own renderer for the game's graphics commands. It contains no ReXGlue code and does not include ReXGlue
headers. The game still runs on ReXGlue, and the shipping renderer is still the one in
[renderer.md](renderer.md); nothing here is used by the game yet.

It has three parts plus a command line tool that runs them on graphics recordings (`.xtr` files, see
`NHL_CAPTURE_TRIGGER` in [renderer.md](renderer.md)):

| Part | Files | Job |
|---|---|---|
| Command reader | `command_reader.*` | Reads the Xbox 360 GPU command packets and keeps the register state for each draw |
| Shader converter | `shader_converter.*` | Turns the console's shader programs into Vulkan GLSL |
| Texture unpacker | `texture.*` | Turns the console's tiled, byte-swapped textures into plain images |
| Recording reader | `trace.*` | Reads `.xtr` files, only for the tool |

The hardware is documented by its public descriptions and by the comments in the ReXGlue SDK. We take facts from
there (bit positions, opcode numbers), never code.

## How each part can fail

Written before the code. The check that catches each failure is in the last column.

### Command reader

| Failure | Result | Check |
|---|---|---|
| Wrong packet length or a missed packet | Every later packet is garbage | Each recorded packet must be used up exactly; draw counts match |
| Constants written to the wrong place or not byte-swapped | Wrong shapes and colours | Register hash at every draw equals the shipping renderer's |
| Skipped side effects (read-modify-write, conditional write, load from memory) | State drifts slowly | Same register hash |
| Predicated packets run when they should be skipped, or the reverse | Extra or missing draws | Draw by draw comparison |
| Wrong shader bound | Wrong material | Shader hashes at every draw |
| Unknown packet ignored silently | Hidden differences | Unknown packets are counted and make the tool fail |
| Damaged or cut off recording | Crash | Bounds are checked on every read; the tool stops with the file offset |

### Shader converter

| Failure | Result | Check |
|---|---|---|
| Unknown instruction or control flow | Missing effect | Conversion fails with the instruction; every recorded shader must convert |
| Wrong operand (swizzle, negate, absolute, relative) | Wrong geometry or colour | Same inputs run on the GPU and in the SDK's CPU interpreter, outputs compared |
| Second operation reads the first one's result | Rare wrong values | Same comparison |
| `0 * infinity` gives NaN (the console gives 0) | Black or flickering pixels | Same comparison, inputs include zeros |
| Vertex format unpacked wrongly | Exploded meshes | Same comparison on the recorded vertex data |
| Loop count or loop address wrong | Broken skinning | Same comparison, on shaders with loops |
| Invalid SPIR-V | Driver crash | `spirv-val` on every module |

### Texture unpacker

| Failure | Result | Check |
|---|---|---|
| Wrong tiling or pitch | Scrambled picture | Unpacked images equal the shipping renderer's; contact sheet by eye |
| Wrong byte order | Wrong colours or block noise | Same |
| Wrong mip address, or small mips read outside their shared tile | Shimmering at distance | Every mip level is compared with the level above it, scaled down |
| Size read past the end of memory | Crash | Bounds are checked before unpacking |
| Format not handled | Missing texture | Unknown formats make the tool fail |

### Drawing

Written down before the code:

| Failure | Result | Check |
|---|---|---|
| A state the renderer does not know (format, primitive, copy mode, several colours) | Something missing or wrong | It is counted and named; any makes `render` fail |
| Wrong Vulkan use | Works here, breaks on another card | `render` runs with the validation layer; any message makes it fail |
| Contents of console video memory reused under another layout | Garbage or leftovers from an older pass | Reported when a pass starts on contents another layout wrote and no clear covers it |
| Clear applied to the wrong place or time | Old frame shines through | Picture compared with the shipping renderer's |
| Texture or vertices changed after a draw already used them | Draw shows the later data | Same picture check, on the last of several frames |
| Copy to a texture not found when sampled | Reads stale guest memory | `render` counts samples of a copied address that did not use the copy |
| Both screen halves drawn in one go although their draws differ | Objects missing in one half | Picture must be identical with and without it |
| Wrong viewport, half pixel, culling, depth or blending | Shifted or missing objects | Picture check |
| Runs out of ring or table space | Crash or wrong draws after a while | `render` repeats the recording many times |

## State

Done and checked on four recordings (menu and three match scenes): all three parts. Not started: drawing. That needs
render targets and copies out of them, pipelines and the draw state, texture upload and caching, index buffers, and
waiting for registers when it reads live commands instead of a recording.

Not covered by any check yet, because it needs pictures: texture sampling in shaders (offsets, level of detail, cube
directions, signed and gamma components), the pixel position register, alpha test, and the final position transform.

## Tool

Needs the Vulkan SDK, with its `Bin` folder on `PATH`.

```
cmake -G Ninja -S shared/renderer/direct -B out/dr/tool -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++
cmake --build out/dr/tool
direct_tool draws <recording.xtr> [reference]
direct_tool shaders <output folder> <recording.xtr>...
direct_tool results <recording.xtr> <shader reference>
direct_tool textures <output folder> <recording.xtr> [texture reference]
direct_tool memory <recording.xtr> <draw> <file>
```

`shared/renderer/direct/tool/check.sh <direct_tool> <recordings> <references> <output>` runs all checks on all
recordings and writes `report.txt`.

Every check ends with a line starting with `PASS` or `FAIL`, and returns 0 or 1.

- `draws` reads the commands. With a reference file it compares the draw arguments, both shaders, all context
  registers and all shader constants of every draw with the shipping renderer's.
- `shaders` converts every shader the recordings draw with, compiles it and runs the SPIR-V validator. The GLSL is
  written to the output folder.
- `results` runs the converted shaders on the GPU with the inputs of the reference file and compares every output.
  Textures read as 0 on both sides, so this covers arithmetic, constants, control flow and vertex formats, not
  sampling, screen-space derivatives or the final position transform.
- `textures` unpacks every texture the draws sample and writes contact sheets (PNG) to the output folder. With a
  reference file it compares every mip level and cube face of every texture constant with the same blocks read
  through the SDK's layout functions. Pictures the GPU draws itself are left out: what memory holds for them depends
  on when the shipping renderer copies them back. It also lists mips that look unlike the level above. The few it
  finds are mostly 1x1 levels and are like that in the game's files.
- `memory` saves guest memory and registers at one draw, for looking into a difference.

To make reference files, replay the same recording in the game with `NHL_REPLAY_XTR=<recording.xtr>`,
`--async_shader_compilation=false`, and `NHL_DRAW_REFERENCE=<file>`,
`NHL_SHADER_REFERENCE=<file>` or `NHL_TEXTURE_REFERENCE=<file>`.

### The SDK's interpreter has bugs

`NHL_SHADER_REFERENCE` uses the SDK's `ShaderInterpreter`, which gets three things wrong. Build the game that writes
the reference with `shared/renderer/direct/tool/reference-interpreter.patch` applied to the SDK, or `results`
reports differences that are not ours:

- Unsigned packed vertex values are not shifted down to their position.
- The position of the first packed component is never set, so signed values are shifted by a random amount.
- The absolute value flag of constants is ignored (the SDK's shader translator does honour it).

The shipping renderer uses the interpreter only to estimate how much of the screen a draw covers.
