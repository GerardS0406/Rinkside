// Link shims for the Linux-built Rust std and unused DRM paths in mesa-switch.
// Symbol inventory/reference: NaGaa95/UnleashedRecomp-NX,
// UnleashedRecomp/os/switch/nvk_switch_stubs.c (read 2026-10-25):
// https://github.com/NaGaa95/UnleashedRecomp-NX/blob/main/UnleashedRecomp/os/switch/nvk_switch_stubs.c
// These are original minimal failure shims, not a POSIX/DRM implementation.
// Keep this small: no fake Linux objects, successful I/O, or DRM allocations.
// Never claim successful file I/O using incompatible glibc struct layouts.
#define _GNU_SOURCE
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
#include <signal.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define UNAVAILABLE(result, symbol, parameters) \
  result symbol parameters { errno = ENOSYS; return (result)-1; }

const char* gnu_get_libc_version(void) { return "2.17"; }
// The prebuilt Rust std uses glibc's numeric constants, not newlib's.
long sysconf(int key) {
  if (key == 30 || key == 8) return 4096;
  if (key == 83 || key == 84) return 3;
  errno = EINVAL;
  return -1;
}
int clock_nanosleep(int clock, int flags, const struct timespec* request, struct timespec* remaining) {
  struct timespec delay = *request;
  if (flags) {
    struct timespec now;
    if (flags != 1 || clock_gettime(clock, &now)) return EINVAL;
    delay.tv_sec -= now.tv_sec;
    delay.tv_nsec -= now.tv_nsec;
    if (delay.tv_nsec < 0) { --delay.tv_sec; delay.tv_nsec += 1000000000; }
    if (delay.tv_sec < 0) return 0;
  }
  return nanosleep(&delay, remaining) ? errno : 0;
}
#undef sigemptyset
#undef sigaddset
// Rust's optional signal setup has no Horizon equivalent. No handler is installed.
int sigemptyset(sigset_t* set) { memset(set, 0, sizeof(*set)); return 0; }
int sigaddset(sigset_t* set, int signal) { (void)set; (void)signal; return 0; }
int sigaction(int signal, const struct sigaction* action, struct sigaction* previous) {
  (void)signal; (void)action;
  if (previous) memset(previous, 0, sizeof(*previous));
  return 0;
}
int sigaltstack(const stack_t* stack, stack_t* previous) {
  (void)stack;
  if (previous) { memset(previous, 0, sizeof(*previous)); previous->ss_flags = SS_DISABLE; }
  return 0;
}
uid_t getuid(void) { return 1; }
pid_t getppid(void) { return 1; }
void* dlsym(void* handle, const char* name) { (void)handle; (void)name; return NULL; }
int pthread_getattr_np(void* thread, void* attributes) { (void)thread; (void)attributes; return ENOSYS; }
int pthread_setname_np(void* thread, const char* name) { (void)thread; (void)name; return 0; }
UNAVAILABLE(int, sched_getaffinity, (pid_t process, size_t size, void* mask))
UNAVAILABLE(int, mprotect, (void* address, size_t size, int protection))
UNAVAILABLE(int, fstatat64, (int fd, const char* path, void* info, int flags))
UNAVAILABLE(int, lstat64, (const char* path, void* info))
UNAVAILABLE(int, openat64, (int fd, const char* path, int flags, ...))
UNAVAILABLE(long, ftruncate64, (int fd, int64_t length))
UNAVAILABLE(long, pread64, (int fd, void* data, size_t size, int64_t offset))
UNAVAILABLE(long, pwrite64, (int fd, const void* data, size_t size, int64_t offset))
UNAVAILABLE(long, preadv, (int fd, const void* vectors, int count, int64_t offset))
UNAVAILABLE(long, pwritev, (int fd, const void* vectors, int count, int64_t offset))
UNAVAILABLE(long, readv, (int fd, const void* vectors, int count))
UNAVAILABLE(long, sendfile64, (int out, int in, int64_t* offset, size_t size))
UNAVAILABLE(long, splice, (int in, int64_t* in_offset, int out, int64_t* out_offset, size_t size, unsigned flags))
UNAVAILABLE(long, copy_file_range, (int in, int64_t* in_offset, int out, int64_t* out_offset, size_t size, unsigned flags))
void* readdir64(void* directory) { (void)directory; errno = ENOSYS; return NULL; }
void* fdopendir(int fd) { (void)fd; errno = ENOSYS; return NULL; }
UNAVAILABLE(int, dirfd, (void* directory))
UNAVAILABLE(int, unlinkat, (int fd, const char* path, int flags))
UNAVAILABLE(int, linkat, (int source_fd, const char* source, int target_fd, const char* target, int flags))
UNAVAILABLE(int, futimens, (int fd, const struct timespec times[2]))
UNAVAILABLE(int, utimensat, (int fd, const char* path, const struct timespec times[2], int flags))
UNAVAILABLE(int, fdatasync, (int fd))
UNAVAILABLE(int, flock, (int fd, int operation))
UNAVAILABLE(int, mkfifo, (const char* path, mode_t mode))
UNAVAILABLE(int, pipe2, (int fds[2], int flags))
UNAVAILABLE(int, accept4, (int fd, void* address, void* length, int flags))
UNAVAILABLE(int, chown, (const char* path, uid_t user, gid_t group))
UNAVAILABLE(int, fchown, (int fd, uid_t user, gid_t group))
UNAVAILABLE(int, lchown, (const char* path, uid_t user, gid_t group))
UNAVAILABLE(int, chroot, (const char* path))
UNAVAILABLE(int, setuid, (uid_t user))
UNAVAILABLE(int, setgid, (gid_t group))
UNAVAILABLE(int, setgroups, (int count, const gid_t* groups))
UNAVAILABLE(int, getpwuid_r, (uid_t user, void* pwd, char* buffer, size_t size, void** result))
UNAVAILABLE(int, execvp, (const char* file, char* const arguments[]))
// Unlike errno-based syscalls, POSIX spawn APIs return the error number.
#define SPAWN_UNAVAILABLE(symbol, parameters) int symbol parameters { return ENOSYS; }
SPAWN_UNAVAILABLE(posix_spawnp, (pid_t* pid, const char* file, const void* actions, const void* attributes, char* const arguments[], char* const environment[]))
SPAWN_UNAVAILABLE(posix_spawn_file_actions_init, (void* actions))
SPAWN_UNAVAILABLE(posix_spawn_file_actions_destroy, (void* actions))
SPAWN_UNAVAILABLE(posix_spawn_file_actions_adddup2, (void* actions, int fd, int target))
SPAWN_UNAVAILABLE(posix_spawnattr_init, (void* attributes))
SPAWN_UNAVAILABLE(posix_spawnattr_destroy, (void* attributes))
SPAWN_UNAVAILABLE(posix_spawnattr_setflags, (void* attributes, short flags))
SPAWN_UNAVAILABLE(posix_spawnattr_setpgroup, (void* attributes, pid_t group))
SPAWN_UNAVAILABLE(posix_spawnattr_setsigdefault, (void* attributes, const void* signals))
UNAVAILABLE(pid_t, waitpid, (pid_t pid, int* status, int options))
UNAVAILABLE(int, waitid, (int type, unsigned id, void* info, int options))
UNAVAILABLE(int, killpg, (int group, int signal))
UNAVAILABLE(int, setpgid, (pid_t pid, pid_t group))
UNAVAILABLE(pid_t, setsid, (void))
UNAVAILABLE(int, pause, (void))
UNAVAILABLE(int, __res_init, (void))

// Only the Linux backend references these; failures prevent accidental use.
void nouveau_ws_bo_destroy(void* bo) { (void)bo; }
UNAVAILABLE(int, nouveau_ws_bo_dma_buf, (void* bo, int* fd))
void* nouveau_ws_bo_from_dma_buf(void* device, int fd, void* size) { (void)device; (void)fd; (void)size; return NULL; }
void* nouveau_ws_bo_new_tiled(void* device, uint64_t size, uint64_t alignment, uint8_t kind, uint16_t mode, unsigned flags) {
  (void)device; (void)size; (void)alignment; (void)kind; (void)mode; (void)flags; return NULL;
}
UNAVAILABLE(int, nouveau_ws_context_create, (void* device, unsigned flags, void** context))
void nouveau_ws_context_destroy(void* context) { (void)context; }
void nouveau_ws_device_destroy(void* device) { (void)device; }
uint64_t nouveau_ws_device_timestamp(void* device) { (void)device; return 0; }
uint64_t nouveau_ws_device_vram_used(void* device) { (void)device; return 0; }
void vk_drm_syncobj_finish(void* device, void* sync) { (void)device; (void)sync; }
