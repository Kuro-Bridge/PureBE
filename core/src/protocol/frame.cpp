#include "kurobridge/purebe/core/protocol/frame.hpp"

namespace kurobridge::purebe::core::protocol {

bool is_valid_envelope(const FrameEnvelope& envelope) noexcept {
    return !envelope.type.empty();
}

} // namespace kurobridge::purebe::core::protocol
