#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace kurobridge::purebe::core::protocol {

// 初始标准错误码（对齐 Protocol src/frame.ts 的 ERROR_CODES，非封闭集合）。
struct ErrorCodes {
    static constexpr std::string_view kProtocolVersionMismatch = "PROTOCOL_VERSION_MISMATCH";
    static constexpr std::string_view kAuthFailed = "AUTH_FAILED";
    static constexpr std::string_view kUnknownFrameType = "UNKNOWN_FRAME_TYPE";
    static constexpr std::string_view kInvalidParams = "INVALID_PARAMS";
    static constexpr std::string_view kForbidden = "FORBIDDEN";
    static constexpr std::string_view kTimeout = "TIMEOUT";
    static constexpr std::string_view kUnavailable = "UNAVAILABLE";
    static constexpr std::string_view kInternalError = "INTERNAL_ERROR";
};

// 服务端已知收帧 type 清单（Peer -> Server，两段式解析的已知/未知分界）。
inline constexpr std::array<std::string_view, 5> kWsInboundTypes = {
    "hello", "ping", "chat", "command", "query",
};

// 服务端已知出帧 type 清单（Server -> Peer）。
inline constexpr std::array<std::string_view, 17> kWsOutboundTypes = {
    "hello_ack",      "pong",         "chat",         "join",        "leave",
    "death",          "advancement",  "kick",         "ban",         "broadcast",
    "server_switch",  "status",       "server_start", "server_stop", "bindings_updated",
    "command_result", "query_result",
};

// 统一事件信封元信息（全 13 个出站事件共用，字段均可选）。
struct EventEnvelopeMeta {
    std::optional<std::string> server_id;
    std::optional<std::string> server_name;
    std::optional<std::uint64_t> timestamp;
};

// 玩家标识字段（playerName 必填；playerUuid 可选，兼容 UUID/Floodgate UUID/基岩 XUID）。
struct PlayerIdentity {
    std::string player_name;
    std::optional<std::string> player_uuid;
};

// 通用结构化错误体（ok: false + 非空 error + 可选 UPPER_SNAKE_CASE code）。
struct ErrorBody {
    std::string error;
    std::optional<std::string> code;
};

// 服务器状态快照（WS status 事件与 query_result(kind="status") 共用）。
struct StatusSnapshot {
    double tps = 0.0;
    std::uint64_t online_players = 0;
    std::uint64_t uptime_seconds = 0;
    std::optional<std::vector<std::string>> players;
};

// ---- 入站消息体（Peer -> Server） ----

struct HelloBody {
    std::string peer_id;
    std::string platform;
    std::string version;
    std::string protocol_version;
    std::optional<std::string> token;
    std::optional<std::string> client;
    std::optional<std::vector<std::string>> capabilities;
};

struct PingBody {
    std::uint64_t timestamp = 0;
};

struct PlatformChatBody {
    std::string channel;
    std::string sender;
    std::string content;
};

struct CommandSource {
    std::string channel;
    std::string user_id;
};

struct CommandBody {
    std::string command;
    CommandSource source;
};

enum class QueryKind {
    Status,
    Bindings,
    Players,
};

[[nodiscard]] constexpr std::string_view to_string(QueryKind kind) noexcept {
    switch (kind) {
    case QueryKind::Status:
        return "status";
    case QueryKind::Bindings:
        return "bindings";
    case QueryKind::Players:
        return "players";
    }
    return "status";
}

[[nodiscard]] constexpr std::optional<QueryKind> parse_query_kind(std::string_view value) noexcept {
    if (value == "status") {
        return QueryKind::Status;
    }
    if (value == "bindings") {
        return QueryKind::Bindings;
    }
    if (value == "players") {
        return QueryKind::Players;
    }
    return std::nullopt;
}

struct QueryBody {
    QueryKind kind = QueryKind::Status;
};

// ---- 出站消息体（Server -> Peer） ----

struct HelloAckOkBody {
    std::string server_id;
    std::string version;
    std::string protocol_version;
    std::vector<std::string> channel_bindings;
    std::optional<std::vector<std::string>> capabilities;
};

using HelloAckBody = std::variant<HelloAckOkBody, ErrorBody>;

struct PongBody {
    std::uint64_t timestamp = 0;
};

struct GameChatBody {
    std::string channel;
    PlayerIdentity player;
    std::string content;
    EventEnvelopeMeta meta;
};

struct JoinBody {
    std::string channel;
    PlayerIdentity player;
    EventEnvelopeMeta meta;
};

struct LeaveBody {
    std::string channel;
    PlayerIdentity player;
    EventEnvelopeMeta meta;
};

struct DeathBody {
    std::string channel;
    PlayerIdentity player;
    std::string message;
    EventEnvelopeMeta meta;
};

enum class AdvancementFrameType {
    Task,
    Goal,
    Challenge,
};

[[nodiscard]] constexpr std::string_view to_string(AdvancementFrameType type) noexcept {
    switch (type) {
    case AdvancementFrameType::Task:
        return "task";
    case AdvancementFrameType::Goal:
        return "goal";
    case AdvancementFrameType::Challenge:
        return "challenge";
    }
    return "task";
}

[[nodiscard]] constexpr std::optional<AdvancementFrameType>
parse_advancement_frame_type(std::string_view value) noexcept {
    if (value == "task") {
        return AdvancementFrameType::Task;
    }
    if (value == "goal") {
        return AdvancementFrameType::Goal;
    }
    if (value == "challenge") {
        return AdvancementFrameType::Challenge;
    }
    return std::nullopt;
}

struct AdvancementBody {
    std::string channel;
    PlayerIdentity player;
    std::string advancement_key;
    std::string title;
    std::optional<AdvancementFrameType> frame_type;
    EventEnvelopeMeta meta;
};

struct KickBody {
    std::string channel;
    PlayerIdentity player;
    std::string reason;
    std::optional<std::string> operator_name;
    EventEnvelopeMeta meta;
};

struct BanBody {
    std::string channel;
    PlayerIdentity player;
    std::string reason;
    std::optional<std::string> operator_name;
    EventEnvelopeMeta meta;
};

enum class BroadcastLevel {
    Info,
    Warn,
    Error,
};

[[nodiscard]] constexpr std::string_view to_string(BroadcastLevel level) noexcept {
    switch (level) {
    case BroadcastLevel::Info:
        return "info";
    case BroadcastLevel::Warn:
        return "warn";
    case BroadcastLevel::Error:
        return "error";
    }
    return "info";
}

[[nodiscard]] constexpr std::optional<BroadcastLevel>
parse_broadcast_level(std::string_view value) noexcept {
    if (value == "info") {
        return BroadcastLevel::Info;
    }
    if (value == "warn") {
        return BroadcastLevel::Warn;
    }
    if (value == "error") {
        return BroadcastLevel::Error;
    }
    return std::nullopt;
}

struct BroadcastBody {
    std::string channel;
    std::string content;
    std::optional<std::string> source;
    std::optional<BroadcastLevel> level;
    EventEnvelopeMeta meta;
};

struct ServerSwitchBody {
    std::string channel;
    PlayerIdentity player;
    std::string from_server;
    std::string to_server;
    EventEnvelopeMeta meta;
};

struct StatusBody {
    StatusSnapshot snapshot;
    EventEnvelopeMeta meta;
};

struct ServerLifecycleBody {
    EventEnvelopeMeta meta;
};

struct BindingsUpdatedBody {
    std::vector<std::string> channel_bindings;
    EventEnvelopeMeta meta;
};

struct CommandResultOkBody {
    std::optional<std::vector<std::string>> output;
    std::optional<std::uint64_t> chunk_index;
    std::optional<std::uint64_t> total_chunks;
    std::optional<bool> is_final;
};

using CommandResultBody = std::variant<CommandResultOkBody, ErrorBody>;

struct QueryStatusOkBody {
    StatusSnapshot data;
};

struct QueryBindingsOkBody {
    std::vector<std::string> data;
};

struct QueryPlayersOkBody {
    std::vector<std::string> data;
};

using QueryResultBody =
    std::variant<QueryStatusOkBody, QueryBindingsOkBody, QueryPlayersOkBody, ErrorBody>;

} // namespace kurobridge::purebe::core::protocol
