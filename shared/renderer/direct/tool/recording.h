// Plays one recording through the command reader.
#pragma once

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>

#include "../command_reader.h"
#include "../trace.h"

struct Recording {
  std::unique_ptr<uint8_t, decltype(&std::free)> owned{nullptr, &std::free};
  uint8_t* memory;
  uint64_t packets = 0;
  double packet_seconds = 0;

  // Guest memory may come from elsewhere, for example from a buffer the GPU can see.
  explicit Recording(uint8_t* guest = nullptr) : memory(guest) {
    if (memory) return;
    owned.reset(static_cast<uint8_t*>(std::calloc(nhl::direct::kMemorySize, 1)));
    memory = owned.get();
  }

  bool Play(const char* path, nhl::direct::CommandReader::Sink* sink) {
    nhl::direct::CommandReader reader(memory, sink);
    nhl::direct::TraceHandler handler;
    handler.packet = [&](const uint32_t* packet, uint32_t count) {
      ++packets;
      const auto start = std::chrono::steady_clock::now();
      const bool ok = reader.Execute(packet, count);
      packet_seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
      return ok;
    };
    handler.registers = [&](uint32_t first, const uint32_t* v, uint32_t n) { reader.SetRegisters(first, v, n); };
    handler.swap = [] {};
    nhl::direct::Trace trace;
    if (!trace.Load(path) || !trace.Play(memory, handler)) {
      std::printf("FAIL %s: %s\n", path, trace.error().c_str());
      return false;
    }
    for (auto [opcode, n] : reader.unknown()) std::printf("FAIL unknown packet 0x%02X, %u times\n", opcode, n);
    return reader.unknown().empty();
  }
};
