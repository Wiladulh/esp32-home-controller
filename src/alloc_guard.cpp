// Nothrow allocation overrides.
//
// In this toolchain the libstdc++ `operator new(size_t, nothrow_t)` forwards to the throwing
// allocator. When a library calls `new (std::nothrow)` under memory pressure, the exception is
// thrown with no handler, so the device aborts instead of returning nullptr. Defining the nothrow
// forms here makes a failed allocation return nullptr, so the caller can refuse the work
// (for example, the web server replies 503 and the AsyncTCP accept path aborts the connection).
#include <cstddef>
#include <cstdlib>
#include <new>

void *operator new(std::size_t size, const std::nothrow_t &) noexcept {
  return std::malloc(size ? size : 1);
}

void *operator new[](std::size_t size, const std::nothrow_t &) noexcept {
  return std::malloc(size ? size : 1);
}
