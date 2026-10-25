# Switch Vulkan / CPU probe

Standalone libnx C++17 homebrew, independent of the game build. Produces
`build/nhl_probe.elf`, `.nacp`, and `.nro`. No Mesa build, deko3d, window surface,
swapchain, loader, or renderer dependency. Vulkan functions link directly to NVK.

## Build (Windows PowerShell, from the repository root)

Prerequisites:

- devkitPro in `C:/devkitPro`: devkitA64, libnx, `tools/bin/elf2nro.exe`,
  `tools/bin/nacptool.exe`.
- CMake at `C:/Program Files/CMake/bin/cmake.exe`; Ninja on `PATH`.
- Separately built [mesa-switch](https://github.com/danfromtico/mesa-switch)
  installed into `C:/devkitPro/portlibs/switch`, including Vulkan headers and
  a `VulkanConfig.cmake` exporting `Vulkan::Vulkan`. This must describe the
  **loaderless static** `libvulkan.a` and its transitive dependencies (including
  Rust archives and platform libraries). A desktop Vulkan SDK library or dynamic
  loader is not a substitute. Configuration intentionally uses CONFIG mode.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\switch_probe\build.ps1
```

Checked-in `generated/*.h` contain uint32_t SPIR-V arrays, so the default build
does not need the Vulkan SDK. To compile GLSL into build-local headers instead:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\switch_probe\build.ps1 -RebuildShaders
```

This uses `C:/VulkanSDK/1.4.363.0/Bin/glslangValidator.exe`, targeting Vulkan 1.1.
To refresh checked-in headers after a shader edit:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\switch_probe\compile_shaders.ps1
```

`build.ps1 -DevkitPro D:/devkitPro` supports another installation. Start with a
fresh build directory when changing toolchains. The toolchain searches only
Switch roots for target packages/libraries, and host tools for programs.
`--allow-multiple-definition` handles duplicated runtimes in NVK's Rust archives.

## Run and capture

Use full application memory (hbmenu via title override); album/applet mode may
not have enough memory for the dense 512 MiB allocation. Start hbmenu's netloader
with Y, then from the PC:

```powershell
& C:\devkitPro\tools\bin\nxlink.exe -s .\tools\switch_probe\build\nhl_probe.nro
```

Alternatively copy the NRO to `sdmc:/switch/nhl_probe/nhl_probe.nro` and launch it.
Output goes to nxlink stdout when connected, the on-screen console, and appends
to `sdmc:/switch/nhl_probe/probe_log.txt` (flushed after each message). Each run
starts with a banner. Press + to exit; the completed summary waits for +.
Cancellation is checked between Vulkan tests and every ~100 ms in the CPU loop.
GPU submission waits are intentionally synchronous; a hung driver may prevent
normal exit. No clocks are changed by the probe.

## What it reports

1. **Discovery / backend requirements:** every physical device, API and driver
   versions (raw driver value plus generic decoding), all device extensions,
   fragment pixel/sample interlock via `vkGetPhysicalDeviceFeatures2`, fragment
   and vertex stores/atomics, sample-rate shading, standard sample locations,
   independent blending, geometry shaders, non-solid fill. Also storage range,
   descriptor/compute/image limits, framebuffer sample-count masks, timestamp
   properties, memory heaps/types and sparse features/queues.
   Geometry and non-solid fill are checked as requested, even though the backend
   can make these conditional through its cvars.
2. **Device:** enables only supported requested features, plus the interlock
   extension when usable. Missing features are individual failures; remaining
   tests continue whenever their own prerequisites allow it.
3. **Memory:** creates/allocates/binds a dense 512 MiB storage buffer, preferring
   a compatible device-local type and falling back to any compatible type.
   Prints requirements, chosen type and flags. Releases it before other tests.
   If buffer sparse residency, binding and a sparse queue are available, also
   creates a 512 MiB sparse virtual buffer and binds one alignment-sized page.
   This tests allocation/binding, not GPU access across all 512 MiB.
4. **Interlock:** attachmentless 256x256 offscreen framebuffer, 64 instances of
   one oversized fullscreen triangle. Each fragment increments its pixel's
   coherent SSBO uint with a non-atomic load/store inside ordered interlock.
   Uses pixel interlock, or sample interlock at 1x if only that is available.
   Transfer-to-fragment and fragment-to-host barriers plus mapped-memory
   invalidation make initialization/readback explicit. Every pixel must equal
   64. Reports wrong count, min/max, CPU submit+wait time, and GPU timestamps
   when supported (timestamp interval excludes the clear/readback).
   A separate pipeline repeats the draw without interlock and reports races.
   **Zero wrong pixels in the unlocked run is inconclusive**, since Vulkan
   does not promise races will be visible on every implementation/scheduling run.
   It never substitutes for an exact interlocked result.
5. **CPU (~3 seconds):** 64 MiB deterministic big-endian packet stream, byte
   swaps, branchy four-way dispatch, hashed writes into a 64 KiB register array.
   Reports packets/second, ns/packet, duration and checksum. Volatile register
   accesses and the printed checksum keep the work observable. Includes periodic
   applet/console polling overhead; this is a comparative synthetic measurement,
   not a predicted emulator framerate. Prints performance mode, applet type,
   `svcGetInfo` process total/used memory and CPU clock before/after. Uses clkrst
   on firmware 8+, pcv on older firmware, reporting service errors when unavailable.

The final PASS requires all required feature checks, attempted Vulkan operations,
the exact interlocked result and CPU allocation to succeed. Advertised sparse
support that fails its test also fails the run; absent sparse support is optional.
An unlocked result with no visible races does not fail the summary. SD log failure
and cancellation do fail it. Tests run per physical device; failures aggregate.
This is a bring-up probe, not proof that the complete renderer will work.

## Backend parity and Horizon uncertainties

Read against the neighboring checkout's `third_party/rexglue-sdk`:
`src/ui/vulkan/vulkan_device.cpp`, `src/graphics/vulkan/render_target_cache.cpp`,
`shared_memory.cpp`, `command_processor.cpp`, and
`include/rex/graphics/pipeline/shader/spirv_translator.h`.
The FSI predicate needs sample OR pixel interlock, fragment stores, sample-rate
shading, standard sample locations, and **shared-memory binding count strictly
less than maxPerStageDescriptorStorageBuffers** (one more slot is EDRAM).
The translator uses 1/2/4 shared-memory bindings at >=512/>=256/otherwise MiB
storage ranges. The probe checks this exact split and verifies each range fits.
The real backend requires device-local shared memory; the probe's explicitly
reported non-local allocation fallback alone does not establish backend parity.

NVK memory type flags, heap availability, sparse binding and timestamp support
must be established on hardware. Readback requires a compatible host-visible
storage-buffer memory type; the probe reports failure if none exists. It handles
non-coherent memory with invalidation and masks timestamp wrap using queue-family
valid bits. Query creation/read failures fall back to CPU timing. Clock-service
access may be unavailable under homebrew permissions.

`nvk_stubs.c` contains original minimal compatibility bodies based on the symbol
inventory in [UnleashedRecomp-NX's Horizon stubs](https://github.com/NaGaa95/UnleashedRecomp-NX/blob/main/UnleashedRecomp/os/switch/nvk_switch_stubs.c).
The [toolchain reference](https://github.com/NaGaa95/UnleashedRecomp-NX/blob/main/toolchains/switch-devkitA64.cmake)
is also attributed in the toolchain. No upstream implementation/license block
is copied wholesale. These shims cover the known prebuilt Linux Rust closure and
dead DRM backend, not general Linux compatibility. File/process operations fail;
optional signal/name setup is inert. A different NVK/Rust archive revision may
need a revised unresolved-symbol inventory. Do not add fake successful DRM or
glibc-layout I/O operations to make a link succeed.

## Local verification

Both translation units were cross-compiled to AArch64 objects using installed
devkitA64/libnx and Vulkan SDK headers, with `-O2 -Wall -Wextra -Werror`
(unused shim parameters and Vulkan aggregate tail initialization excluded).
All four GLSL variants compiled and passed `spirv-val --target-env vulkan1.1`.
The build script reached the expected missing `VulkanConfig.cmake` prerequisite
on this machine. Final static linking/NRO production awaits the separately
installed NVK package; no hardware execution or Mesa build was performed.
