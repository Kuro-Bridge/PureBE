#include "kurobridge/purebe/core/business/bridge_runtime.hpp"
#include "test_util.hpp"

#include <string>
#include <utility>
#include <vector>

namespace {

using namespace kurobridge::purebe::core;

class MemoryLogger final : public server::KbLogger {
public:
    void log(server::LogLevel level, std::string_view message) override {
        entries.emplace_back(level, std::string(message));
    }

    std::vector<std::pair<server::LogLevel, std::string>> entries;
};

class FakeAdapter final : public business::PlatformAdapter {
public:
    [[nodiscard]] std::string_view platform_name() const noexcept override { return "fake-be"; }

    void run_on_main_thread(std::function<void()> task) override {
        if (task) {
            std::move(task)();
        }
    }

    void broadcast_message(std::string_view message) override {
        broadcasts.emplace_back(message);
    }

    [[nodiscard]] business::CommandResult execute_command(std::string_view command) override {
        return business::CommandResult{true, std::string("executed: ") + std::string(command)};
    }

    std::vector<std::string> broadcasts;
};

} // namespace

int main() {
    MemoryLogger logger;
    FakeAdapter adapter;
    business::BridgeRuntime runtime(adapter, logger);

    PUREBE_ASSERT(runtime.state() == business::RuntimeState::Stopped);

    business::PureConfig cfg{};
    cfg.server_id = "be-test";
    cfg.ws.port = 25582;

    PUREBE_ASSERT(runtime.start(cfg));
    PUREBE_ASSERT(runtime.state() == business::RuntimeState::Running);
    PUREBE_ASSERT(runtime.config().ws.port == 25582);

    // 重复启动应返回 false 并记录告警日志。
    PUREBE_ASSERT(!runtime.start(cfg));

    // 热重载应平滑切换配置。
    cfg.ws.port = 25583;
    PUREBE_ASSERT(runtime.reload(cfg));
    PUREBE_ASSERT(runtime.state() == business::RuntimeState::Running);
    PUREBE_ASSERT(runtime.config().ws.port == 25583);

    runtime.stop();
    PUREBE_ASSERT(runtime.state() == business::RuntimeState::Stopped);
    PUREBE_ASSERT(!logger.entries.empty());

    return 0;
}
