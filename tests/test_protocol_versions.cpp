#include "kurobridge/purebe/core/protocol/frame.hpp"
#include "kurobridge/purebe/core/protocol/protocol_versions.hpp"
#include "test_util.hpp"

#include <string>
#include <vector>

namespace {

using namespace kurobridge::purebe::core::protocol;

void test_versions_and_compat() {
    PUREBE_ASSERT(ProtocolVersions::kProtocolName == "kurobridge-ws");
    PUREBE_ASSERT(ProtocolVersions::kProtocolVersion == "1.0.0");
    PUREBE_ASSERT(ProtocolVersions::kWsSubprotocol == "kurobridge-ws.v1");
    PUREBE_ASSERT(ProtocolVersions::kCapabilityCommandStreaming == "command_streaming");
    PUREBE_ASSERT(ProtocolVersions::fixture_dir_name() == "v1.0");

    const auto parsed = VersionCompat::parse("1.2.3");
    PUREBE_ASSERT(parsed.has_value());
    PUREBE_ASSERT(parsed->major == 1 && parsed->minor == 2 && parsed->patch == 3);

    PUREBE_ASSERT(!VersionCompat::parse("").has_value());
    PUREBE_ASSERT(!VersionCompat::parse("1.0").has_value());
    PUREBE_ASSERT(!VersionCompat::parse("1.0.0.0").has_value());
    PUREBE_ASSERT(!VersionCompat::parse("v1.0.0").has_value());
    PUREBE_ASSERT(!VersionCompat::parse("1.0.0-alpha").has_value());
    PUREBE_ASSERT(!VersionCompat::parse("-1.0.0").has_value());

    // 主版本兼容区间判定
    PUREBE_ASSERT(VersionCompat::is_compatible("1.0.0", "1.0.0"));
    PUREBE_ASSERT(VersionCompat::is_compatible("1.2.5", "1.0.0"));
    PUREBE_ASSERT(VersionCompat::is_compatible("0.2.0", "0.3.0"));
    PUREBE_ASSERT(!VersionCompat::is_compatible("2.0.0", "1.0.0"));
    PUREBE_ASSERT(!VersionCompat::is_compatible("0.5.0", "1.0.0"));
    PUREBE_ASSERT(!VersionCompat::is_compatible("bad", "1.0.0"));
    PUREBE_ASSERT(!VersionCompat::is_compatible("1.0.0", "bad"));
}

void test_codec_roundtrip_and_validation() {
    const std::string uuid = "123e4567-e89b-12d3-a456-426614174000";

    // 入站 hello roundtrip
    HelloBody hello{
        .peer_id = "peer-1",
        .platform = "koishi",
        .version = "1.0.0",
        .protocol_version = "1.0.0",
        .token = "secret",
        .client = "koishi-kurobridge/1.0.0",
        .capabilities = std::vector<std::string>{"command_streaming"},
    };
    const auto hello_wire =
        FrameCodec::encode(FrameCodec::make_request("hello", uuid, to_json(hello)));
    const auto hello_frame = FrameCodec::parse_wire(hello_wire);
    const auto parsed_hello = InboundFrames::parse_hello(hello_frame);
    PUREBE_ASSERT(parsed_hello.peer_id == "peer-1");
    PUREBE_ASSERT(parsed_hello.token.has_value() && *parsed_hello.token == "secret");
    PUREBE_ASSERT(parsed_hello.capabilities.has_value() && parsed_hello.capabilities->size() == 1);

    // 出站 hello_ack (ok + error) roundtrip
    HelloAckBody ack_ok = HelloAckOkBody{
        .server_id = "srv-be",
        .version = "0.1.0",
        .protocol_version = "1.0.0",
        .channel_bindings = {"114514"},
        .capabilities = std::vector<std::string>{"command_streaming"},
    };
    const auto ack_ok_wire =
        FrameCodec::encode(FrameCodec::make_request("hello_ack", uuid, to_json(ack_ok)));
    const auto parsed_ack_ok = OutboundFrames::parse_hello_ack(FrameCodec::parse_wire(ack_ok_wire));
    PUREBE_ASSERT(std::holds_alternative<HelloAckOkBody>(parsed_ack_ok));
    PUREBE_ASSERT(std::get<HelloAckOkBody>(parsed_ack_ok).server_id == "srv-be");

    HelloAckBody ack_err = ErrorBody{
        .error = "auth failed",
        .code = std::string(ErrorCodes::kAuthFailed),
    };
    const auto ack_err_wire =
        FrameCodec::encode(FrameCodec::make_request("hello_ack", uuid, to_json(ack_err)));
    const auto parsed_ack_err =
        OutboundFrames::parse_hello_ack(FrameCodec::parse_wire(ack_err_wire));
    PUREBE_ASSERT(std::holds_alternative<ErrorBody>(parsed_ack_err));
    PUREBE_ASSERT(std::get<ErrorBody>(parsed_ack_err).code == ErrorCodes::kAuthFailed);

    // 事件帧严格 header 校验：多余 header 字段应被拒绝
    const auto extra_header_frame = FrameCodec::parse_wire(
        R"({"header":{"type":"chat","extra":1},"body":{"channel":"114514","sender":"A","content":"hi"}})");
    bool rejected_extra_header = false;
    try {
        InboundFrames::validate(extra_header_frame);
    } catch (const FrameValidationException&) {
        rejected_extra_header = true;
    }
    PUREBE_ASSERT(rejected_extra_header);

    // command_result 分段一致性校验：chunkIndex >= totalChunks 应拒绝
    const auto bad_chunk_frame = FrameCodec::parse_wire(
        R"({"header":{"type":"command_result","id":"123e4567-e89b-12d3-a456-426614174000"},"body":{"ok":true,"output":["a"],"chunkIndex":2,"totalChunks":2,"isFinal":true}})");
    bool rejected_bad_chunk = false;
    try {
        OutboundFrames::validate(bad_chunk_frame);
    } catch (const FrameValidationException&) {
        rejected_bad_chunk = true;
    }
    PUREBE_ASSERT(rejected_bad_chunk);

    // 已知帧表判定
    PUREBE_ASSERT(InboundFrames::is_known_type("hello"));
    PUREBE_ASSERT(!InboundFrames::is_known_type("hello_ack"));
    PUREBE_ASSERT(OutboundFrames::is_known_type("query_result"));
    PUREBE_ASSERT(!OutboundFrames::is_known_type("query"));
}

} // namespace

int main() {
    test_versions_and_compat();
    test_codec_roundtrip_and_validation();
    return 0;
}
