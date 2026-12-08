#pragma once

#include <functional>
#include <string>
#include <string_view>

namespace kurobridge::purebe::core::business {

struct CommandResult {
    bool success = false;
    std::string output;
};

// 平台薄壳必须实现的宿主能力契约。
// 所有游戏事件采集、主线程调度、消息广播与命令执行均通过该接口与核心解耦。
class PlatformAdapter {
public:
    virtual ~PlatformAdapter() = default;

    // 返回平台标识（例如 "endstone" / "levilamina"）。
    [[nodiscard]] virtual std::string_view platform_name() const noexcept = 0;

    // 将任务投递至服务端主线程执行。
    virtual void run_on_main_thread(std::function<void()> task) = 0;

    // 向游戏内全体在线玩家广播消息。
    virtual void broadcast_message(std::string_view message) = 0;

    // 在服务端控制台上下文中执行命令并返回输出。
    [[nodiscard]] virtual CommandResult execute_command(std::string_view command) = 0;
};

} // namespace kurobridge::purebe::core::business
