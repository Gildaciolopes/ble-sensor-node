#pragma once

#include <cstddef>
#include <cstdint>

namespace bsn {

/// Injected byte sink. One call carries one complete frame (one packet on the link).
class Transport {
 public:
  /// Returns false if the transport refused the frame; callers treat that as a lost packet.
  virtual bool write(const std::uint8_t* data, std::size_t len) noexcept = 0;

 protected:
  ~Transport() = default;
};

}  // namespace bsn
