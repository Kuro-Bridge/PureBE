#include "standalone_adapter.hpp"
#include "test_util.hpp"

#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

namespace {

using kurobridge::purebe::standalone::StandaloneAdapter;

void test_player_roster_and_status() {
    StandaloneAdapter adapter(16);
    PUREBE_ASSERT(adapter.platform_name() == "standalone");
    PUREBE_ASSERT(!adapter.server_version().empty());
    PUREBE_ASSERT(adapter.online_players().empty());

    const std::string steve_xuid = adapter.player_join("Steve");
    PUREBE_ASSERT(!steve_xuid.empty());
    PUREBE_ASSERT(adapter.is_player_online("Steve"));
    PUREBE_ASSERT(adapter.find_player_xuid("Steve") == steve_xuid);

    const std::string alex_xuid = adapter.player_join("Alex", std::string("2535000000000001"));
    PUREBE_ASSERT(alex_xuid == "2535000000000001");

    const auto status = adapter.server_status();
    PUREBE_ASSERT(status.online_players == 2U);
    PUREBE_ASSERT(status.max_players == 16U);
    PUREBE_ASSERT(status.players.size() == 2U);

    const auto list_res = adapter.execute_command("list");
    PUREBE_ASSERT(list_res.success);
    PUREBE_ASSERT(list_res.output.find("2/16") != std::string::npos);
    PUREBE_ASSERT(list_res.output.find("Steve") != std::string::npos);
    PUREBE_ASSERT(list_res.output.find("Alex") != std::string::npos);

    const auto left = adapter.player_leave("Steve");
    PUREBE_ASSERT(left.has_value());
    PUREBE_ASSERT(*left == steve_xuid);
    PUREBE_ASSERT(!adapter.is_player_online("Steve"));
    PUREBE_ASSERT(adapter.online_players().size() == 1U);
}

void test_whitelist_and_commands() {
    std::vector<std::string> observed;
    StandaloneAdapter adapter(20,
                              [&observed](std::string_view msg) { observed.emplace_back(msg); });

    PUREBE_ASSERT(adapter.whitelist_list().empty());

    const auto add_res = adapter.execute_command("whitelist add Steve");
    PUREBE_ASSERT(add_res.success);

    const auto add_alias = adapter.execute_command("/allowlist add \"Alex\"");
    PUREBE_ASSERT(add_alias.success);

    const auto wl = adapter.whitelist_list();
    PUREBE_ASSERT(wl.size() == 2U);
    PUREBE_ASSERT(wl[0] == "Alex");
    PUREBE_ASSERT(wl[1] == "Steve");

    const auto list_cmd = adapter.execute_command("whitelist list");
    PUREBE_ASSERT(list_cmd.success);
    PUREBE_ASSERT(list_cmd.output == "Alex\nSteve");

    const auto rm_res = adapter.execute_command("whitelist remove Steve");
    PUREBE_ASSERT(rm_res.success);
    PUREBE_ASSERT(adapter.whitelist_list().size() == 1U);

    const auto rm_missing = adapter.whitelist_remove("NotExists");
    PUREBE_ASSERT(!rm_missing.success);

    const auto say_res = adapter.execute_command("say Hello Bedrock");
    PUREBE_ASSERT(say_res.success);
    PUREBE_ASSERT(observed.size() == 1U);
    PUREBE_ASSERT(observed[0] == "[Server] Hello Bedrock");
    PUREBE_ASSERT(adapter.broadcast_history().size() == 1U);

    const auto unknown_res = adapter.execute_command("nonexistent_cmd");
    PUREBE_ASSERT(!unknown_res.success);
}

void test_main_thread_queue_and_pump() {
    StandaloneAdapter adapter;

    // 1. 手动排空模式
    int counter = 0;
    adapter.run_on_main_thread([&counter]() { counter += 1; });
    adapter.run_on_main_thread([&counter]() { counter += 2; });
    PUREBE_ASSERT(adapter.pending_main_thread_tasks() == 2U);
    PUREBE_ASSERT(adapter.drain_main_thread_tasks() == 2U);
    PUREBE_ASSERT(counter == 3);
    PUREBE_ASSERT(adapter.pending_main_thread_tasks() == 0U);

    // 2. 后台泵模式
    adapter.start_main_thread_pump();
    std::atomic<int> async_counter{0};
    for (int i = 0; i < 5; ++i) {
        adapter.run_on_main_thread(
            [&async_counter]() { async_counter.fetch_add(1, std::memory_order_relaxed); });
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (async_counter.load(std::memory_order_relaxed) < 5 &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    adapter.stop_main_thread_pump();
    PUREBE_ASSERT(async_counter.load(std::memory_order_relaxed) == 5);
}

} // namespace

int main() {
    test_player_roster_and_status();
    test_whitelist_and_commands();
    test_main_thread_queue_and_pump();
    return 0;
}
