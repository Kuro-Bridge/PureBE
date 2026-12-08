#pragma once

#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace kurobridge::purebe::core::business {

// 线程安全的配置驱动频道绑定表。
// SSOT 为当前生效配置的 channels；replace() 在集合语义发生变化时返回 true 并同步通知全部监听器。
class ConfigBindingStore {
  public:
    using ChangeListener = std::function<void(const std::vector<std::string>&)>;

    explicit ConfigBindingStore(std::vector<std::string> initial_channels = {});

    // 获取当前已绑定频道快照（线程安全）。
    [[nodiscard]] std::vector<std::string> bound_channels() const;

    // 判断指定频道是否在当前绑定集合内（线程安全）。
    [[nodiscard]] bool is_bound(std::string_view channel) const;

    // 注册绑定集合变化监听器（仅在集合语义变化时触发）。
    void add_change_listener(ChangeListener listener);

    // 整表替换：集合语义变化返回 true 并通知全部监听器；集合相同仅更新快照顺序并返回 false。
    bool replace(const std::vector<std::string>& next_channels);

  private:
    mutable std::mutex mutex_;
    std::vector<std::string> channels_;
    std::vector<ChangeListener> listeners_;
};

} // namespace kurobridge::purebe::core::business
