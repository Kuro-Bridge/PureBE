#include "kurobridge/purebe/core/protocol/frame.hpp"
#include "kurobridge/purebe/core/protocol/protocol_versions.hpp"
#include "test_util.hpp"

int main() {
    using namespace kurobridge::purebe::core::protocol;

    PUREBE_ASSERT(ProtocolVersions::kProtocolName == "kurobridge-ws");
    PUREBE_ASSERT(ProtocolVersions::kProtocolVersion == "1.0.0");
    PUREBE_ASSERT(ProtocolVersions::fixture_dir_name() == "v1.0");

    FrameEnvelope empty_frame{};
    PUREBE_ASSERT(!is_valid_envelope(empty_frame));

    FrameEnvelope hello_frame{};
    hello_frame.type = "hello";
    PUREBE_ASSERT(is_valid_envelope(hello_frame));

    return 0;
}
