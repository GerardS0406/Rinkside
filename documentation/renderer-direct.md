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

## Tool

```
cmake -G Ninja -S shared/renderer/direct -B out/dr/tool -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++
cmake --build out/dr/tool
out/dr/tool/direct_tool draws <recording.xtr> [reference]
```

`draws` reads the commands. With a reference file it compares the draw arguments, both shaders, all context
registers and all shader constants of every draw with the shipping renderer's. To make a reference, replay the same
recording in the game with `NHL_REPLAY_XTR=<recording.xtr>` and `NHL_DRAW_REFERENCE=<file>`.
