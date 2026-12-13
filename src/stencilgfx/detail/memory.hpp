#pragma once

#include <cstddef>
#include <cstdlib>
#include <cstring>

namespace stencil::gfx::detail {

// Raster paths and coverage runs are short-lived. Small blocks stay in fast
// heap memory. On WROVER, Arduino-ESP32 registers PSRAM with the standard heap,
// so the core owns the internal/external placement policy. Keeping the standard
// allocation family also makes realloc portable across ESP-IDF core versions.
// Wrapped display tiles never allocate here.
inline void* rendererAllocate(std::size_t bytes) noexcept {
  if (bytes == 0) return nullptr;
  return std::malloc(bytes);
}

inline void* rendererCallocate(std::size_t count, std::size_t bytes) noexcept {
  if (count == 0 || bytes == 0 || count > static_cast<std::size_t>(-1) / bytes) {
    return nullptr;
  }
  const std::size_t total = count * bytes;
  void* memory = rendererAllocate(total);
  if (memory) std::memset(memory, 0, total);
  return memory;
}

inline void* rendererReallocate(void* memory, std::size_t bytes) noexcept {
  if (bytes == 0) {
    std::free(memory);
    return nullptr;
  }
  // Treat the first growth as allocation explicitly. This is the normal path
  // for renderer arrays/strokers and is portable across C library versions.
  if (!memory) return rendererAllocate(bytes);
  return std::realloc(memory, bytes);
}

inline void rendererDeallocate(void* memory) noexcept {
  if (!memory) return;
  std::free(memory);
}

}  // namespace stencil::gfx::detail
