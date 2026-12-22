#pragma once

#include <rex/hook.h>
#include <dlfcn.h>
#include <stdexcept>
namespace {
using Import = void (*)(PPCContext&, uint8_t*);
inline Import KernelImport(const char* name) {
  static void* kernel = dlopen("@executable_path/librexkernel.dylib", RTLD_NOW | RTLD_LOCAL | RTLD_FIRST);
  auto fn = kernel ? reinterpret_cast<Import>(dlsym(kernel, name)) : nullptr;
  if (!fn) throw std::runtime_error(std::string("Missing kernel import ") + name);
  return fn;
}
}
