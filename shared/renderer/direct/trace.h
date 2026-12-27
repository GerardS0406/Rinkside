// Reader for graphics recordings (.xtr). Only the command line tool uses it.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace nhl::direct {

// Unpacks one raw snappy block. False if the data is damaged or does not give exactly out_size bytes.
bool SnappyUnpack(const uint8_t* in, size_t in_size, uint8_t* out, size_t out_size);

struct TraceHandler {
  // One packet, header included, as recorded (big-endian).
  std::function<bool(const uint32_t* dwords, uint32_t count)> packet;
  // Values in host byte order.
  std::function<void(uint32_t first, const uint32_t* values, uint32_t count)> registers;
  std::function<void()> swap;
  // Optional. Recorded memory that differs from what was there before.
  std::function<void(uint32_t address, uint32_t size)> written;
  // Optional. The display's 256 entry colour table, 10 bits each: blue lowest.
  std::function<void(const uint32_t* table)> gamma;
};

class Trace {
 public:
  bool Load(const std::string& path);
  // Plays the whole recording. Recorded memory goes to `memory` (512 MB of guest RAM) before the packet using it.
  bool Play(uint8_t* memory, const TraceHandler& handler);
  const std::string& error() const { return error_; }

 private:
  bool Fail(const char* what, size_t offset);
  std::vector<uint8_t> data_;
  std::string error_;
};

}  // namespace nhl::direct
