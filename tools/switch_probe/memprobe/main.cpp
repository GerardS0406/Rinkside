// Horizon guest-memory feasibility probe. See README.md for interpretation.
#include <switch.h>
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <sys/stat.h>
#include <unistd.h>

extern "C" {
alignas(16) u8 __nx_exception_stack[0x8000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);
}

namespace {
constexpr size_t MiB = 1ull << 20, Page = 0x1000, Gap = 0x20000000;
FILE* g_screen = nullptr;
FILE* g_log = nullptr;
int g_failures = 0;
PadState g_pad;
bool g_running = true;
void Log(const char* format, ...) {
  char text[2048];
  va_list args;
  va_start(args, format);
  vsnprintf(text, sizeof(text), format, args);
  va_end(args);
  fputs(text, stdout); fflush(stdout);
  if (g_screen) { fputs(text, g_screen); fflush(g_screen); }
  if (g_log) { fputs(text, g_log); fflush(g_log); }
  consoleUpdate(nullptr);
}
bool Check(bool pass, const char* what) {
  Log("%s: %s\n", pass ? "PASS" : "FAIL", what);
  if (!pass) ++g_failures;
  return pass;
}
bool Rc(Result rc, const char* what) {
  Log("%s: %s rc=0x%08x (module=%u description=%u)%s\n",
      R_SUCCEEDED(rc) ? "PASS" : "FAIL", what, rc, R_MODULE(rc), R_DESCRIPTION(rc),
      rc == 0xF001 ? " NO PERMISSION" : "");
  if (R_FAILED(rc)) ++g_failures;
  return R_SUCCEEDED(rc);
}
bool Pump() {
  if (!g_running) return false;
  g_running = appletMainLoop();
  padUpdate(&g_pad);
  if (padGetButtonsDown(&g_pad) & HidNpadButton_Plus) g_running = false;
  consoleUpdate(nullptr);
  return g_running;
}
void Risk(const char* what) {
  Log("BEFORE: %s (logs flushed)\n", what);
  if (g_log) fsync(fileno(g_log));
}
u64 Info(InfoType type, const char* name) {
  u64 value = 0;
  Result rc = svcGetInfo(&value, type, CUR_PROCESS_HANDLE, 0);
  Rc(rc, name);
  Log("  %s = 0x%llx (%llu bytes / %.2f MiB)\n", name,
      (unsigned long long)value, (unsigned long long)value, double(value) / MiB);
  return value;
}
bool Query(void* p, size_t size, u32 wanted, const char* name) {
  // Query the entire interval, including the final page of a large mapping.
  uintptr_t cur = uintptr_t(p), end = cur + size;
  bool ok = true;
  while (cur < end) {
    MemoryInfo m{}; u32 pi = 0;
    Result rc = svcQueryMemory(&m, &pi, cur);
    Log("%s: query %s @%p rc=0x%08x state=0x%x perm=0x%x attr=0x%x span=0x%llx\n",
        R_SUCCEEDED(rc) ? "PASS" : "FAIL", name, (void*)cur, rc,
        m.type, m.perm, m.attr, (unsigned long long)m.size);
    if (R_FAILED(rc) || m.addr + m.size <= cur) return false;
    ok &= (m.perm & wanted) == wanted;
    cur = std::min<uintptr_t>(end, m.addr + m.size);
  }
  return ok;
}
void* g_base = nullptr;
size_t g_reserved_size = 0;
VirtmemReservation* g_reservation = nullptr;
void AddressSpace() {
  Log("\n=== 1. Address space ===\n");
  Info(InfoType_AliasRegionAddress, "AliasRegionAddress");
  Info(InfoType_AliasRegionSize, "AliasRegionSize");
  Info(InfoType_HeapRegionAddress, "HeapRegionAddress");
  Info(InfoType_HeapRegionSize, "HeapRegionSize");
  Info(InfoType_AslrRegionAddress, "AslrRegionAddress");
  Info(InfoType_AslrRegionSize, "AslrRegionSize");
  Info(InfoType_StackRegionAddress, "StackRegionAddress");
  Info(InfoType_StackRegionSize, "StackRegionSize");
  Info(InfoType_TotalMemorySize, "TotalMemorySize");
  Info(InfoType_UsedMemorySize, "UsedMemorySize");
  for (size_t size : {4608 * MiB, 2560 * MiB, 1536 * MiB}) {
    virtmemLock();
    void* p = virtmemFindAslr(size, Page);
    VirtmemReservation* rv = p ? virtmemAddReservation(p, size) : nullptr;
    virtmemUnlock();
    Log("%s: virtmemFindAslr + reservation %zu MiB addr=%p (pointer API; no Result)\n",
        rv ? "PASS" : "FAIL", size / MiB, p);
    if (!rv) { ++g_failures; continue; }
    if (!g_reservation) { g_reservation = rv; g_base = p; g_reserved_size = size; }
    else { virtmemLock(); virtmemRemoveReservation(rv); virtmemUnlock(); }
    // Smaller probes must not be excluded by our own retained reservation.
    break;
  }
  Log("Largest successfully reserved TESTED size: %zu MiB (not an exhaustive maximum).\n", g_reserved_size / MiB);
  Log("Reservation is libnx bookkeeping, not kernel PROT_NONE; all probe mappings use its interior explicitly.\n");
}

void* g_backing = nullptr;
size_t g_backing_size = 0;
bool g_backing_safe = true;
void Backing() {
  Log("\n=== 2. Backing ===\n");
  Log("loader heap override=%d addr=%p bytes=%llu\n", envHasHeapOverride(),
      envGetHeapOverrideAddr(), (unsigned long long)envGetHeapOverrideSize());
  // Grow only beyond the WHOLE current kernel heap, never resize to 512 MiB:
  // hbloader/newlib may already own a much larger heap with live allocations.
  u64 heap = 0; Result irc = svcGetInfo(&heap, InfoType_HeapRegionAddress, CUR_PROCESS_HANDLE, 0);
  MemoryInfo m{}; u32 pi = 0;
  if (R_SUCCEEDED(irc) && R_SUCCEEDED(svcQueryMemory(&m, &pi, heap)) && m.type == MemType_Heap) {
    // Heap may be split by loader state; walk all adjacent heap segments.
    u64 end = m.addr + m.size;
    for (;;) {
      MemoryInfo next{};
      if (R_FAILED(svcQueryMemory(&next, &pi, end)) || next.type != MemType_Heap || !next.size) break;
      end = next.addr + next.size;
    }
    size_t old_size = end - heap;
    Log("Current kernel heap=%zu MiB; allocator arena is not automatically extended by SVC.\n", old_size / MiB);
    void* grown = nullptr;
    Risk("svcSetHeapSize growth by 512 MiB, then restore original heap size");
    if (Rc(svcSetHeapSize(&grown, old_size + 512 * MiB), "grow heap by 512 MiB")) {
      Log("growth base=%p; extra tail deliberately not given to malloc\n", grown);
      void* restored = nullptr;
      Rc(svcSetHeapSize(&restored, old_size), "restore heap size (no allocations in tail)");
    }
  } else Log("SKIP: heap growth (kernel heap base unavailable/not heap; loader arena left intact)\n");
  auto stats = mallinfo();
  Log("newlib arena=%zu free-listed=%zu allocated=%zu (unclaimed arena tail may be additional)\n",
      size_t(stats.arena), size_t(stats.fordblks), size_t(stats.uordblks));
  for (size_t size : {512 * MiB, 256 * MiB, 128 * MiB}) {
    Risk("aligned_alloc guest physical backing");
    g_backing = aligned_alloc(Page, size);
    Log("%s: aligned_alloc(%zu MiB)=%p (allocator API; no Result)\n", g_backing ? "PASS" : "FAIL", size / MiB, g_backing);
    if (!g_backing) { ++g_failures; continue; }
    g_backing_size = size;
    // Force every backing page to be writable before lending it to an SVC.
    memset(g_backing, 0, size);
    Check(Query(g_backing, size, Perm_Rw, "backing"), "entire backing RW");
    break;
  }
  Info(InfoType_TotalMemorySize, "TotalMemorySize after allocation");
  Info(InfoType_UsedMemorySize, "UsedMemorySize after allocation");
}

enum Method { Move, Code, ProcessCode, Process, Transfer, Shared, Count };
const char* const Names[] = {"MapMemory", "CodeMemory", "MapProcessCodeMemory", "MapProcessMemory", "TransferMemory", "SharedMemory"};
struct Outcome {
  bool tested = false, rw = false, fixed = false, protect = false, cleanup = true;
  size_t max_size = 0, max_any_size = 0;
} g_out[Count];
bool g_heap_protect = false;
int g_fault_method = -1;
const char* g_fault_status = "SKIP (not attempted yet)";

bool Protect(void* p, const char* label) {
  Log("--- 4. protection: %s @%p ---\n", label, p);
  Risk("svcSetMemoryPermission R then RW (no deliberate access while R)");
  bool r = Rc(svcSetMemoryPermission(p, Page, Perm_R), "set page R");
  bool rq = r && Query(p, Page, Perm_R, "protected page");
  MemoryInfo m{}; u32 pi = 0;
  rq = rq && R_SUCCEEDED(svcQueryMemory(&m, &pi, uintptr_t(p))) && m.perm == Perm_R;
  bool rw = Rc(svcSetMemoryPermission(p, Page, Perm_Rw), "restore page RW");
  bool wq = Query(p, Page, Perm_Rw, "restored page");
  return Check(r && rq && rw && wq, "R-only and RW permissions verified");
}

struct Session {
  Method method;
  size_t size;
  void* a;
  void* b;
  Handle handle = INVALID_HANDLE;
  bool ma = false, mb = false;
  explicit Session(Method method_, size_t size_) : method(method_), size(size_) {
    // Full reservation tests real guest offsets. Smaller reservations test the
    // same +512 MiB separation and explicitly cannot validate the full model.
    uintptr_t offset = g_reserved_size >= 4608 * MiB ? 0xA0000000ull : 0;
    a = (void*)(uintptr_t(g_base) + offset);
    b = (void*)(uintptr_t(a) + Gap);
  }
  bool Map(void* dst, bool second) {
    Result rc = 0;
    switch (method) {
      case Move: rc = svcMapMemory(dst, g_backing, size); break;
      case Code:
        rc = svcControlCodeMemory(handle, second ? CodeMapOperation_MapSlave : CodeMapOperation_MapOwner, dst, size, Perm_Rw);
        break;
      case ProcessCode:
        rc = svcMapProcessCodeMemory(envGetOwnProcessHandle(), uintptr_t(dst), uintptr_t(g_backing), size); break;
      case Process:
        rc = svcMapProcessMemory(dst, envGetOwnProcessHandle(), uintptr_t(g_backing), size); break;
      case Transfer: rc = svcMapTransferMemory(handle, dst, size, Perm_Rw); break;
      case Shared: rc = svcMapSharedMemory(handle, dst, size, Perm_Rw); break;
      default: break;
    }
    bool mapped = Rc(rc, second ? "map B at chosen offset RW" : "map A at chosen offset RW");
    if (mapped && (method == ProcessCode || method == Process))
      Rc(svcSetProcessMemoryPermission(envGetOwnProcessHandle(), uintptr_t(dst), size, Perm_Rw), "process alias permission RW");
    return mapped;
  }
  bool Open() {
    Risk("create mapping object / lend heap backing");
    switch (method) {
      case Code:
        if (!Rc(svcCreateCodeMemory(&handle, g_backing, size), "svcCreateCodeMemory")) return false;
        break;
      case Transfer:
        if (!Rc(svcCreateTransferMemory(&handle, g_backing, size, Perm_Rw), "svcCreateTransferMemory owner RW")) return false;
        break;
      case Shared: {
        SharedMemory s{};
        if (!Rc(shmemCreate(&s, size, Perm_Rw, Perm_Rw), "shmemCreate local/remote RW (privileged SVC)")) return false;
        handle = s.handle;
        // Use two descriptors of the same object, not shmemMap twice on one
        // descriptor (that is a wrapper AlreadyMapped error, not kernel policy).
        SharedMemory t{};
        shmemLoadRemote(&t, handle, size, Perm_Rw);
        bool first = Rc(shmemMap(&s), "shmemMap automatic address A");
        bool second = Rc(shmemMap(&t), "shmemMap same handle automatic address B");
        if (first && second) Verify(s.map_addr, t.map_addr, false);
        bool clean = true;
        if (second) clean &= Rc(shmemUnmap(&t), "shmemUnmap automatic B");
        if (first) clean &= Rc(shmemUnmap(&s), "shmemUnmap automatic A");
        if (!clean) { g_out[method].cleanup = false; return false; }
        // Keep handle alive for fixed-address raw SVC tests below.
        break;
      }
      default: break;
    }
    if (method != Shared) Query(g_backing, size, Perm_Rw, "source after object creation");
    Risk("map A at fixed address");
    ma = Map(a, false);
    if (method != Shared) Query(g_backing, size, Perm_Rw, "source after A (never touch if no RW)");
    Risk("map B at A+0x20000000");
    mb = Map(b, true);
    if (method == Code && !mb) {
      // Report the supported read-only / executable JIT alternative as well.
      mb = Rc(svcControlCodeMemory(handle, CodeMapOperation_MapSlave, b, size, Perm_R), "CodeMemory slave R fallback");
      if (!mb) mb = Rc(svcControlCodeMemory(handle, CodeMapOperation_MapSlave, b, size, Perm_Rx), "CodeMemory slave RX fallback");
    }
    if (ma) Query(a, size, Perm_Rw, "mapped A permissions");
    if (mb) Query(b, size, Perm_Rw, "mapped B permissions");
    Log("mapping size=%zu bytes; installed A=%d B=%d\n", size, ma, mb);
    if (method != Shared) Query(g_backing, size, Perm_Rw, "source after B (never touch if no RW)");
    if (ma && method != Shared && Query(g_backing, size, Perm_Rw, "source RW prerequisite")) {
      Log("--- original backing + first alias (does not prove chosen A/B offsets) ---\n");
      Verify(g_backing, a, false);
    }
    return ma && mb;
  }
  bool Verify(void* va, void* vb, bool fixed) {
    bool arw = Query(va, size, Perm_Rw, "view A");
    bool brw = Query(vb, size, Perm_Rw, "view B");
    bool both = arw && brw;
    Log("%s: two simultaneous RW views; A_RW=%d B_RW=%d\n", both ? "PASS" : "FAIL", arw, brw);
    if (!both) {
      // One-way coherence is useful for the R/RX code slave, but not sufficient.
      if (arw && Query(vb, size, Perm_R, "readable B")) {
        Risk("one-way A write / B read; source heap is not touched");
        *(volatile u32*)va = 0x13579bdf;
        Check(*(volatile u32*)vb == 0x13579bdf, "one-way coherence only (insufficient)");
      }
      return false;
    }
    Risk("bidirectional volatile alias writes at first/middle/last page");
    bool coherent = true;
    for (size_t off : {size_t(0), (size / 2) & ~(Page - 1), size - Page}) {
      auto* pa = (volatile u32*)(uintptr_t(va) + off);
      auto* pb = (volatile u32*)(uintptr_t(vb) + off);
      *pa = 0x12345678; asm volatile("dmb ish" ::: "memory");
      coherent &= *pb == 0x12345678;
      *pb = 0x87654321; asm volatile("dmb ish" ::: "memory");
      coherent &= *pa == 0x87654321;
    }
    if (!Check(coherent, "bidirectional alias coherence")) return false;
    auto& out = g_out[method];
    out.rw = true;
    out.max_any_size = std::max(out.max_any_size, size);
    if (fixed) { out.fixed = true; out.max_size = std::max(out.max_size, size); }
    bool protection = Protect(va, "view A");
    protection &= Protect(vb, "view B");
    out.protect |= protection;
    if (protection && g_fault_method < 0 && (fixed || (va == g_backing && vb == a))) g_fault_method = method;
    return true;
  }
  bool Close() {
    Risk("unmap aliases and close object; retain backing on any cleanup failure");
    bool ok = true;
    for (bool second : {true, false}) {
      bool mapped = second ? mb : ma;
      if (!mapped) continue;
      void* dst = second ? b : a;
      Result rc = 0;
      switch (method) {
        case Move: rc = svcUnmapMemory(dst, g_backing, size); break;
        case Code: rc = svcControlCodeMemory(handle, second ? CodeMapOperation_UnmapSlave : CodeMapOperation_UnmapOwner, dst, size, Perm_None); break;
        case ProcessCode: rc = svcUnmapProcessCodeMemory(envGetOwnProcessHandle(), uintptr_t(dst), uintptr_t(g_backing), size); break;
        case Process: rc = svcUnmapProcessMemory(dst, envGetOwnProcessHandle(), uintptr_t(g_backing), size); break;
        case Transfer: rc = svcUnmapTransferMemory(handle, dst, size); break;
        case Shared: rc = svcUnmapSharedMemory(handle, dst, size); break;
        default: break;
      }
      ok &= Rc(rc, second ? "unmap B" : "unmap A");
      MemoryInfo m{}; u32 pi = 0;
      Result qr = svcQueryMemory(&m, &pi, uintptr_t(dst));
      ok &= Check(R_SUCCEEDED(qr) && m.type == MemType_Unmapped, "alias address unmapped after cleanup");
    }
    if (handle != INVALID_HANDLE) ok &= Rc(svcCloseHandle(handle), "close mapping handle");
    if (method != Shared) {
      bool restored = Query(g_backing, size, Perm_Rw, "source after cleanup");
      ok &= Check(restored, "source RW restored after cleanup");
    }
    g_out[method].cleanup &= ok;
    if (!ok && method != Shared) g_backing_safe = false;
    return ok;
  }
};

void NativeMapMemory() {
  // svcMapMemory destinations are constrained to the stack region. A failed
  // general-ASLR placement must not conceal its actual source permission rule.
  if (!g_backing || !g_backing_safe) return;
  Log("--- MapMemory native stack-region diagnostic (outside fixed reservation) ---\n");
  Risk("svcMapMemory to native stack-region destination");
  virtmemLock();
  void* dst = virtmemFindStack(Page, Page);
  Result rc = dst ? svcMapMemory(dst, g_backing, Page) : Result(0);
  virtmemUnlock();
  if (!dst) { Log("SKIP: virtmemFindStack returned null\n"); return; }
  if (!Rc(rc, "svcMapMemory to native stack region")) return;
  bool source_rw = Query(g_backing, Page, Perm_Rw, "MapMemory original source after native map");
  bool dest_rw = Query(dst, Page, Perm_Rw, "MapMemory native destination");
  Log("%s: native MapMemory simultaneous source/destination RW (source=%d dst=%d)\n",
      source_rw && dest_rw ? "PASS" : "FAIL", source_rw, dest_rw);
  if (source_rw && dest_rw) {
    Session probe(Move, Page);
    probe.Verify(g_backing, dst, false);
  }
  Risk("unmap native stack-region diagnostic");
  bool clean = Rc(svcUnmapMemory(dst, g_backing, Page), "unmap native MapMemory");
  clean &= Query(g_backing, Page, Perm_Rw, "native MapMemory source restored");
  g_out[Move].cleanup &= clean;
  if (!clean) g_backing_safe = false;
}

void Aliases() {
  Log("\n=== 3. Aliasing candidates (4 KiB first; then 512/256/128 MiB) ===\n");
  Log("own process handle=0x%x; syscall hints are advisory, actual Result is authoritative\n", envGetOwnProcessHandle());
  for (unsigned svc : {0x01u, 0x02u, 0x04u, 0x13u, 0x15u, 0x28u, 0x4bu, 0x4cu, 0x50u, 0x51u, 0x73u, 0x74u, 0x77u})
    Log("  SVC 0x%02x hinted=%d\n", svc, envIsSyscallHinted(svc));
  for (int i = 0; i < Count && Pump(); ++i) {
    Method method = Method(i);
    Log("\n--- %s ---\n", Names[i]);
    if (!g_reservation || (method != Shared && (!g_backing || !g_backing_safe))) {
      Log("SKIP: no reserved range or safe backing\n"); continue;
    }
    if ((method == Process || method == ProcessCode) && envGetOwnProcessHandle() == INVALID_HANDLE) {
      Log("SKIP: loader did not supply real own-process handle\n"); continue;
    }
    g_out[i].tested = true;
    Session small(method, Page);
    bool opened = small.Open();
    if (opened) small.Verify(small.a, small.b, true);
    if (!opened) Log("FAIL: could not install both chosen views\n");
    if (!small.Close()) continue;
    if (method == Move) NativeMapMemory();
    bool works = g_out[i].rw;
    // Large probes measure maximum successful TESTED mapping, not a hard limit.
    // Run even for one-way-only methods so their 512 MiB SVC limit is visible.
    for (size_t size : {512 * MiB, 256 * MiB, 128 * MiB}) {
      if (method != Shared && size > g_backing_size) {
        Log("SKIP: %zu MiB mapping (only %zu MiB backing allocated)\n", size / MiB, g_backing_size / MiB); continue;
      }
      if (!g_backing_safe && method != Shared) break;
      Log("--- %s size=%zu MiB ---\n", Names[i], size / MiB);
      Session large(method, size);
      bool pair = large.Open();
      bool verified = pair && large.Verify(large.a, large.b, true);
      bool cleaned = large.Close();
      if (!cleaned || verified) break;
      // If the page-sized test proves the method cannot alias RW, one large
      // attempt suffices; fallback sizes cannot change its permission policy.
      if (!works) break;
    }
  }
  Log("SKIP: additional RW mechanism: no other unprivileged libnx API found.\n"
      "MapPhysicalMemory supplies new backing, not another view of the same pages.\n"
      "Sources and privileged alternatives are cited in memprobe/README.md.\n");
}

void Summary() {
  Log("\n=== SUMMARY (PASS/FAIL are observed capability, not hardware predictions) ===\n"
      "method                 RW pair fixed-offset max-tested protection cleanup\n");
  for (int i = 0; i < Count; ++i) {
    auto& o = g_out[i];
    Log("%-22s %-7s %-12s %7.3f MiB %-10s %s\n", Names[i],
        !o.tested ? "SKIP" : o.rw ? "PASS" : "FAIL",
        !o.tested ? "SKIP" : o.fixed ? "PASS" : "FAIL", double(o.max_size) / MiB,
        !o.rw ? "SKIP" : o.protect ? "PASS" : "FAIL", !o.tested ? "SKIP" : o.cleanup ? "PASS" : "FAIL");
    if (o.rw) Log("  maximum RW-pair size at ANY tested addresses: %.3f MiB\n", double(o.max_any_size) / MiB);
  }
  Log("AS largest tested reservation=%zu MiB @%p; full 4.5 GiB=%s; backing=%zu MiB\n",
      g_reserved_size / MiB, g_base, g_reserved_size >= 4608 * MiB ? "PASS" : "FAIL", g_backing_size / MiB);
  Log("plain heap protection=%s; recoverable faults=%s\n", g_heap_protect ? "PASS" : "FAIL", g_fault_status);
  Log("Fixed column means chosen A/B, B-A=0x20000000; max-tested is simultaneous RW size.\n"
      "Two views are necessary but not proof all four runtime views work; no GPU/MMIO execution tested.\n");
}

// Exception handler only uses general registers and SVCs. No libc, filesystem,
// allocation, console or mutex calls in exception context. Detail is logged on
// the resumed path; debug output announces dispatch before attempting repair.
void* g_fault_page = nullptr;
volatile u32 g_fault_count = 0;
volatile Result g_fault_rc = 0;
volatile u64 g_fault_far = 0, g_fault_pc = 0;
volatile u32 g_fault_esr = 0, g_fault_type = 0;
std::atomic<bool> g_watch_done{false};
std::atomic<bool> g_watch_armed{false};
void Watchdog(void*) {
  while (!g_watch_armed.load(std::memory_order_acquire)) {
    if (g_watch_done.load(std::memory_order_acquire)) return;
    svcSleepThread(10000000);
  }
  for (int i = 0; i < 50; ++i) {
    svcSleepThread(100000000);
    if (g_watch_done.load(std::memory_order_acquire)) return;
  }
  // Avoid libc locks if the faulting thread is blocked in the kernel.
  static constexpr char text[] = "FAIL: memprobe exception watchdog expired; exiting process\n";
  svcOutputDebugString(text, sizeof(text) - 1);
  svcExitProcess();
}

void FaultTest() {
  Log("\n=== 5. Exception recovery LAST ===\n");
  u64 debug = 0;
  Result drc = svcGetInfo(&debug, InfoType_DebuggerAttached, INVALID_HANDLE, 0);
  Rc(drc, "IsCurrentProcessBeingDebugged");
  Log("debugged=%llu; custom entry attempts user exception dispatch regardless\n", (unsigned long long)debug);
  Log("Requires kernel user exception dispatch enabled and hbloader forwarding process exceptions to this NRO.\n"
      "Handler presence / syscall hint alone cannot prove dispatch. Fatal handling may preempt watchdog.\n");
  void* plain = nullptr;
  Session alias(g_fault_method >= 0 ? Method(g_fault_method) : Shared, Page);
  bool alias_open = false;
  if (g_heap_protect) {
    plain = aligned_alloc(Page, Page);
    g_fault_page = plain;
  } else if (g_fault_method >= 0 && (g_backing_safe || g_fault_method == Shared)) {
    alias.Open();
    alias_open = alias.ma || alias.mb || alias.handle != INVALID_HANDLE;
    if (alias.ma && Query(alias.a, Page, Perm_Rw, "fault alias")) g_fault_page = alias.a;
  }
  if (!g_fault_page) {
    g_fault_status = "SKIP (no protectable page)";
    if (g_fault_method >= 0 && !plain) alias.Close();
    return;
  }
  *(volatile u32*)g_fault_page = 0;
  Thread watchdog{};
  bool created = Rc(threadCreate(&watchdog, Watchdog, nullptr, nullptr, 0x4000, 0x2c, -2), "create 5-second fault watchdog");
  bool started = created && Rc(threadStart(&watchdog), "start fault watchdog");
  if (!started) {
    g_fault_status = "SKIP (watchdog unavailable)";
    if (created) threadClose(&watchdog);
    if (plain) free(plain);
    if (alias_open) alias.Close();
    return;
  }
  Risk("protect fault page R; next volatile store must fault and retry same PC");
  bool ro = Rc(svcSetMemoryPermission(g_fault_page, Page, Perm_R), "fault page set R");
  MemoryInfo m{}; u32 pi = 0;
  bool verified_ro = ro && R_SUCCEEDED(svcQueryMemory(&m, &pi, uintptr_t(g_fault_page))) && m.perm == Perm_R;
  if (verified_ro) {
    g_fault_status = "PENDING (if log ends here, dispatch/recovery failed or process was terminated)";
    Summary();
    Risk("DELIBERATE WRITE TO READ-ONLY PAGE; no further risky tests after this");
    g_watch_armed.store(true, std::memory_order_release);
    *(volatile u32*)g_fault_page = 0xcafef00d;
    asm volatile("dmb ish" ::: "memory");
    g_watch_done.store(true, std::memory_order_release);
    Log("handler: count=%u type=0x%x FAR=0x%llx PC=0x%llx ESR=0x%x restore rc=0x%08x\n",
        g_fault_count, g_fault_type, (unsigned long long)g_fault_far,
        (unsigned long long)g_fault_pc, g_fault_esr, g_fault_rc);
    bool pass = g_fault_count == 1 && R_SUCCEEDED(g_fault_rc) && *(volatile u32*)g_fault_page == 0xcafef00d;
    g_fault_status = Check(pass, "faulting store resumed and landed") ? "PASS" : "FAIL";
  } else {
    g_fault_status = "SKIP (R-only permission not established)";
    g_watch_done.store(true, std::memory_order_release);
  }
  Rc(threadWaitForExit(&watchdog), "watchdog stopped");
  Rc(threadClose(&watchdog), "watchdog closed");
  bool restored = Rc(svcSetMemoryPermission(g_fault_page, Page, Perm_Rw), "fault page final restore RW");
  if (plain && restored) free(plain);
  if (alias_open) alias.Close();
  g_fault_page = nullptr;
}
} // namespace

// Exception-safe hexadecimal logging without printf, allocation, or locks.
extern "C" __attribute__((target("general-regs-only")))
void memprobe_debug_hex(const char* label, size_t length, u64 value) {
  char digits[19];
  digits[0] = '0'; digits[1] = 'x'; digits[18] = '\n';
  for (unsigned i = 0; i < 16; ++i) {
    unsigned nibble = (value >> ((15 - i) * 4)) & 15;
    digits[2 + i] = nibble < 10 ? '0' + nibble : 'a' + nibble - 10;
  }
  svcOutputDebugString(label, length);
  svcOutputDebugString(digits, sizeof(digits));
}

extern "C" __attribute__((target("general-regs-only")))
void __libnx_exception_handler(ThreadExceptionDump* ctx) {
  ++g_fault_count;
  g_fault_far = ctx->far.x;
  g_fault_pc = ctx->pc.x;
  g_fault_esr = ctx->esr;
  g_fault_type = ctx->error_desc;
  memprobe_debug_hex("memprobe exception type=", 23, ctx->error_desc);
  memprobe_debug_hex("FAR=", 4, ctx->far.x);
  memprobe_debug_hex("PC=", 3, ctx->pc.x);
  memprobe_debug_hex("ESR=", 4, ctx->esr);
  // Reject repeated/unrelated/non-write faults instead of an infinite retry.
  if (g_fault_count != 1 || !g_fault_page || ctx->far.x != uintptr_t(g_fault_page) ||
      (ctx->esr >> 26) != 0x24 || !(ctx->esr & (1u << 6))) svcExitProcess();
  g_fault_rc = svcSetMemoryPermission(g_fault_page, Page, Perm_Rw);
  memprobe_debug_hex("restore RW rc=", 14, g_fault_rc);
  if (R_FAILED(g_fault_rc)) svcExitProcess();
}

extern "C" __attribute__((target("general-regs-only")))
Result memprobe_exception_dispatch(u64 type, ThreadExceptionFrameA64* frame) {
  // Static storage avoids a large exception-stack memset or SIMD codegen.
  static ThreadExceptionDump dump;
  dump.error_desc = type;
  dump.pc.x = frame->elr_el1;
  dump.far.x = frame->far;
  dump.esr = frame->esr;
  __libnx_exception_handler(&dump);
  return 0; // Assembly returns via svcReturnFromException; original PC unchanged.
}

int main() {
  consoleInit(nullptr);
  int screen_fd = dup(STDOUT_FILENO);
  if (screen_fd >= 0) g_screen = fdopen(screen_fd, "w");
  Result socket_rc = socketInitializeDefault();
  int nxlink = R_SUCCEEDED(socket_rc) ? nxlinkStdio() : -1;
  if (nxlink < 0 && g_screen) { fclose(g_screen); g_screen = nullptr; }
  mkdir("sdmc:/switch", 0777);
  mkdir("sdmc:/switch/nhl_memprobe", 0777);
  g_log = fopen("sdmc:/switch/nhl_memprobe/memprobe_log.txt", "a");
  padConfigureInput(1, HidNpadStyleSet_NpadStandard);
  padInitializeDefault(&g_pad);
  Log("\n=== NHL Horizon memory probe v1 ===\n"
      "Use full-RAM hbmenu title takeover. Expected test environment: Atmosphere 1.12.1 / HOS 23.0.x.\n"
      "Observed HOS=%u.%u.%u applet=%d; socket rc=0x%x nxlink=%d\n"
      "SD log: sdmc:/switch/nhl_memprobe/memprobe_log.txt\n",
      unsigned((hosversionGet() >> 16) & 255), unsigned((hosversionGet() >> 8) & 255),
      unsigned(hosversionGet() & 255), int(appletGetAppletType()), socket_rc, nxlink);
  Check(g_log != nullptr, "append SD log");
  AddressSpace();
  Backing();
  void* plain = aligned_alloc(Page, Page);
  if (plain) {
    g_heap_protect = Protect(plain, "plain heap");
    // Never hand a possibly still read-only page back to malloc.
    if (Query(plain, Page, Perm_Rw, "plain heap final")) free(plain);
  } else Log("SKIP: plain heap protection allocation failed\n");
  Aliases();
  Summary(); // Always persisted before the intentional fault.
  if (Pump()) FaultTest();
  else g_fault_status = "SKIP (cancelled)";
  Summary();
  if (g_backing && g_backing_safe) free(g_backing);
  if (g_reservation) {
    virtmemLock(); virtmemRemoveReservation(g_reservation); virtmemUnlock();
  }
  Log("\n%d failed capability/check calls (expected unsupported APIs also count).\nPress + to exit.\n", g_failures);
  while (Pump()) svcSleepThread(16000000);
  if (g_log) fclose(g_log);
  if (g_screen) fclose(g_screen);
  if (nxlink >= 0) close(nxlink);
  if (R_SUCCEEDED(socket_rc)) socketExit();
  consoleExit(nullptr);
  return 0;
}
