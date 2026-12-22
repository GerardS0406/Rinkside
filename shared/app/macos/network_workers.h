#pragma once

#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

namespace nhl::online::detail {
// The title owns pending receive events. Stop producers and release pins
// while the guest kernel and its object table still exist.
inline std::atomic_bool stopping{false};
inline std::mutex workers_mutex;
inline std::vector<std::thread> workers;

template<class Func>
void StartWorker(Func task) {
  std::lock_guard lock(workers_mutex);
  if (!stopping) workers.emplace_back(std::move(task));
}

void StopNetwork();
}  // namespace nhl::online::detail
