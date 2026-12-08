#include "kurobridge/purebe/core/business/config_binding_store.hpp"

#include <algorithm>
#include <unordered_set>

namespace kurobridge::purebe::core::business {

ConfigBindingStore::ConfigBindingStore(std::vector<std::string> initial_channels)
    : channels_(std::move(initial_channels)) {}

std::vector<std::string> ConfigBindingStore::bound_channels() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return channels_;
}

bool ConfigBindingStore::is_bound(std::string_view channel) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return std::find(channels_.begin(), channels_.end(), channel) != channels_.end();
}

void ConfigBindingStore::add_change_listener(ChangeListener listener) {
    if (!listener) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    listeners_.push_back(std::move(listener));
}

bool ConfigBindingStore::replace(const std::vector<std::string>& next_channels) {
    std::vector<ChangeListener> listeners_copy;
    std::vector<std::string> snapshot;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const std::unordered_set<std::string> old_set(channels_.begin(), channels_.end());
        const std::unordered_set<std::string> new_set(next_channels.begin(), next_channels.end());
        if (old_set == new_set) {
            channels_ = next_channels;
            return false;
        }
        channels_ = next_channels;
        snapshot = channels_;
        listeners_copy = listeners_;
    }

    for (const auto& listener : listeners_copy) {
        if (listener) {
            listener(snapshot);
        }
    }
    return true;
}

} // namespace kurobridge::purebe::core::business
