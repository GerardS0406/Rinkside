# NHL Horizon memory probe

Independent libnx-only app, `nhl_memprobe.nro`. The Vulkan/CPU probe is unchanged.
Logging, `Check`, console duplication, nxlink redirection, SD append logging,
controller pumping, and the CMake/toolchain conventions follow the parent probe.

Build from the repository root in PowerShell:

```powershell
$env:DEVKITPRO = 'C:/devkitPro'
$env:PATH = 'C:\Users\vezin\AppData\Local\Microsoft\WinGet\Packages\Ninja-build.Ninja_Microsoft.Winget.Source_8wekyb3d8bbwe;C:\devkitPro\tools\bin;' + $env:PATH
./tools/switch_probe/build_memprobe.ps1
```

Output: `tools/switch_probe/memprobe/build/nhl_memprobe.nro` (ignored build
directory). No Mesa, Vulkan SDK, or runtime SDK checkout is needed. Compilation
uses `-Wall -Wextra -Werror`. Only compilation and static inspection can be done
here; there are no claimed hardware results.

Copy the NRO to the SD card and launch from hbmenu in **full-RAM title takeover**.
The requested target environment is Atmosphere 1.12.1 / firmware 23.0.x; the app
prints its observed firmware and applet type, but does not verify the Atmosphere
release. Capture nxlink stdout if available. The persistent append log is
`sdmc:/switch/nhl_memprobe/memprobe_log.txt`. Press **+** to exit after testing
or cancel between methods. A failed capability call is expected for unsupported
APIs; the failure count is not an overall runtime-port verdict.

## What is measured

1. Reports alias, heap, ASLR and stack address/size, and total/used process
   memory with SVC result codes. Finds and retains the first successful range
   from 4608, 2560, 1536 MiB using locked `virtmemFindAslr` plus
   `virtmemAddReservation`. The summary reports the **largest successfully
   tested size**, not the absolute maximum free hole. This reservation is libnx
   bookkeeping: it prevents cooperating libnx allocators from selecting that
   interval, without physically allocating 4.5 GiB or installing PROT_NONE PTEs.
2. Queries the existing kernel heap, attempts growth by 512 MiB, then restores
   its original size before allocating anything in the extension. It never
   shrinks the existing loader/newlib heap to a guessed size or changes the
   allocator's live arena. Reports heap override, arena statistics, and memory
   budget; allocates aligned 512/256/128 MiB backing in descending order and
   writes every page. The SVC growth result and allocator capacity are separate
   observations. Loader override arenas can differ from the kernel heap.
3. Tries MapMemory, CodeMemory, MapProcessCodeMemory, MapProcessMemory,
   TransferMemory, and SharedMemory separately, continuing after errors. For a
   4.5 GiB reservation A is `base + 0xA0000000`, B is `base + 0xC0000000`.
   Smaller reservations use A=base and B=A+0x20000000, explicitly testing only
   the reduced layout. Each method tries to map the same backing at both A/B.
   Where accessible, it also tests the original heap source against A; success
   there only sets the arbitrary-address RW-pair column.

   Queries permissions across the whole mapping before dereferencing, then
   tests volatile writes/readback in both directions at first, middle, and last
   pages with memory barriers. These are coherence samples, not an exhaustive
   stress test. Source memory with no RW permission is never touched. CodeMemory
   tries slave RW, then R and RX alternatives; an R/RX slave can demonstrate
   one-way coherence but fails the runtime requirement. The process methods use
   the real loader-supplied own-process handle and request RW via
   SetProcessMemoryPermission; missing handles produce SKIP.

   MapMemory also gets a native stack-region diagnostic, because its legal
   destination region may exclude the selected ASLR interval. SharedMemory
   first uses two shmem descriptors of the same handle with `shmemMap`, then
   uses raw MapSharedMemory SVCs for caller-chosen addresses. Calling shmemMap
   twice on the *same descriptor* would only test libnx's AlreadyMapped guard.
   A `0xF001` result is explicitly labeled NO PERMISSION.

   Large trials attempt 512, 256, 128 MiB, bounded by available heap backing for
   source-backed methods. After a successful fixed RW pair, smaller sizes are
   unnecessary. If the page test cannot produce RW aliases, one large trial
   still reports its SVC behavior. The summary's maximum is the largest
   successfully tested **fixed simultaneous RW pair**, not a claimed SVC size
   limit. Every installed mapping is explicitly unmapped, queried for unmapped
   state, and its handle closed; original backing is checked RW again. Unsafe
   backing is retained instead of freed/reused after cleanup failure.
4. Changes one 4 KiB plain heap page and both views of every verified RW pair
   to R-only and back to RW, checking actual permissions. These checks run while
   each alias exists, before cleanup. No deliberate fault occurs at this stage.
5. Last, selects a protectable plain heap page, or recreates a protectable alias,
   establishes verified R-only permission, prints and persists a provisional
   summary, then attempts a volatile store. A five-second watchdog is armed
   immediately before the store. A successful handler restores RW and retries
   the exact original PC; the main path requires exactly one fault and checks
   that the value landed. The final summary is printed after recovery.

## Exception mechanism and limits

Libnx's default exception assembly converts the kernel exception frame into a
diagnostic dump, redirects execution to `__libnx_exception_handler`, and breaks
if that handler returns. Merely calling ReturnFromException from that diagnostic
handler is too late: the original user exception has already been returned.
See [libnx exception.s](https://github.com/switchbrew/libnx/blob/master/nx/source/runtime/exception.s).

This app defines `__libnx_exception_handler`, the aligned exception stack and
its size, plus a strong `__libnx_exception_entry` used by libnx crt0. Its small
assembly wrapper preserves x9–x30 on the dedicated stack and leaves the kernel
`ThreadExceptionFrameA64` unchanged. The handler and dispatcher use only general
registers, preserving FP/SIMD state without touching it. After permission repair
the wrapper invokes `svcReturnFromException(0)`; the kernel restores frame
registers, SP, PSTATE and the original faulting PC. Register/frame definitions
come from the installed `switch/arm/thread_context.h`; entry routing is documented
in [libnx switch_crt0.s](https://github.com/switchbrew/libnx/blob/master/nx/source/runtime/switch_crt0.s).

The handler emits type/FAR/PC/ESR and restore result through OutputDebugString
using a small hexadecimal formatter. It avoids libc, SD, nxlink and console locks
in exception context; detailed results are flushed to nxlink/SD after resumption.
Unexpected faults, repeated faults, and failed permission repair exit the process
instead of retrying forever. The watchdog also exits using SVCs, without libc.
Fatal kernel handling can terminate the process before any watchdog runs. A log
ending at PENDING is evidence that recovery did not complete, not a measured
specific error code or proof that a particular loader flag is missing.

The presence of a handler does not enable delivery. Kernel user exception
dispatch must be enabled, and hbloader must forward the process exception entry
to this NRO. Atmosphere's [HandleUserException](https://github.com/Atmosphere-NX/Atmosphere/blob/master/libraries/libmesosphere/source/arch/arm64/kern_exception_handlers.cpp)
checks the target-system user-exception setting before entering the process
handler. Process/debugger configuration may also affect delivery. The app prints
debugger status and syscall hints; those are diagnostics rather than a reliable
dispatch preflight. No kernel configuration or permissions are modified.

## Porting interpretation

| Test | PASS means | FAIL / SKIP means |
|---|---|---|
| 4.5 GiB reservation | A candidate interval exists for the current full layout. | Smaller intervals only support a redesigned/reduced layout; review title address-space configuration. |
| 512 MiB allocation | Required physical backing fits in this launch mode. | 256/128 MiB is diagnostic only; the full runtime needs more budget or a memory redesign. |
| Two RW aliases | Shared pages remain coherently writable through both views. | Moving pages or RW/RX JIT pairs cannot implement simultaneous RW physical mirrors. |
| Fixed offsets | Both views coexist at exact guest offsets within one reserved interval. | Arbitrary aliases alone cannot support generated `base + guest_address` accesses. |
| 512 MiB mapping + cleanup | Required view size works and mappings can be safely rebuilt. | Investigate per-state limits, smaller mapping chunks, or another backing mechanism; cleanup failure prevents safe reuse. |
| R/RW page changes | This memory state can support page-based write watches. | Use explicit dirty tracking or another legal protection mechanism for that state. |
| Fault retry and landed store | This environment delivers and resumes the tested write fault. | Current access-violation write watching/MMIO needs another implementation or loader/kernel configuration. |

The model was checked against the sibling SDK checkout's `src/system/xmemory.cpp`
(4 GiB guest VA plus 512 MiB physical view, A/C/E physical aliases, GPU writeback
overlay), `src/core/memory_posix.cpp` (shared mmap backing and mprotect),
`src/system/mmio_handler.cpp` (write watches and MMIO fault handling), and
`src/core/exception_handler_posix.cpp` (resume/edit fault context). These SDK
sources are absent from this worktree; no SDK changes are included.

Even a full PASS here only validates two views and one simple fault. The actual
port must additionally validate A/C/E plus the physical view simultaneously,
the 0x7F GPU writeback overlay, independent protection/watch policy on all views,
multithreaded fault races, and GPU cache/coherence behavior. The ARM64 MMIO
decoder/context-editing path also needs separate validation.

If aliasing is unavailable, use one physical view and translate physical guest
segments to a masked offset (`guest & 0x1fffffff`) in generated memory accesses.
Apply this only to the physical mirror segments; ordinary guest virtual ranges,
the GPU writeback overlay and MMIO need their own routing. This requires changing
generated code and CPU/GPU/native pointer translation consistently. Expect extra
address classification/masking or lookup instructions on memory accesses, more
register pressure and helper/branch overhead for slow cases. The cost requires
measurement; it is not a free replacement for host aliases. If protection/faults
also fail, instrument stores for dirty-page tracking and route MMIO explicitly,
with additional hot-path checks and synchronization.

## API references / other candidates

* [libnx virtmem implementation](https://github.com/switchbrew/libnx/blob/master/nx/source/kernel/virtmem.c): reservation bookkeeping and ASLR/stack/code region selection.
* [libnx jit.c](https://github.com/switchbrew/libnx/blob/master/nx/source/kernel/jit.c): CodeMemory owner RW/slave RX and legacy process-code mapping patterns.
* [Atmosphere code-memory SVCs](https://github.com/Atmosphere-NX/Atmosphere/blob/master/libraries/libmesosphere/source/svc/kern_svc_code_memory.cpp): permission validation and own-process extension. JIT support alone does not imply RW/RW aliases.
* [libnx shmem.c](https://github.com/switchbrew/libnx/blob/master/nx/source/kernel/shmem.c): same-handle descriptors and wrapper mapping behavior.
* [libnx SVC declarations](https://github.com/switchbrew/libnx/blob/master/nx/include/switch/kernel/svc.h): MapMemory source reprotection, privileged SVCs, transfer/shared/physical/device-address mappings.

No additional unprivileged libnx mechanism creating a second CPU RW view was
identified. MapPhysicalMemory allocates backing at an address, rather than
aliasing caller-owned pages. Device address spaces create device mappings, not
CPU aliases. Privileged process-memory/shared-memory APIs are already tested;
physical-address mapping would require privileges and a trustworthy physical
page description and is not a suitable unprivileged substitute. These are
source-based constraints, not conclusions about the user's hardware run.
