#include "kurobridge/purebe/core/business/whitelist_service.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <nlohmann/json.hpp>
#include <utility>

namespace kurobridge::purebe::core::business {

namespace {

bool equals_ignore_case(std::string_view lhs, std::string_view rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(lhs[i])) !=
            std::tolower(static_cast<unsigned char>(rhs[i]))) {
            return false;
        }
    }
    return true;
}

} // namespace

bool WhitelistService::is_valid_username(std::string_view player) const {
    const std::string text(player);
    return std::regex_match(text, username_pattern_);
}

void WhitelistService::record_binding_locked(const std::string& user_key,
                                             const std::string& player) {
    const std::string player_lower = to_lower_ascii(player);
    owner_by_player_lower_[player_lower] = user_key;
    auto& list = bindings_by_user_[user_key];
    for (const auto& existing : list) {
        if (equals_ignore_case(existing, player)) {
            return;
        }
    }
    list.push_back(player);
}

void WhitelistService::remove_player_record_locked(std::string_view player) {
    const std::string player_lower = to_lower_ascii(player);
    const auto owner_it = owner_by_player_lower_.find(player_lower);
    if (owner_it == owner_by_player_lower_.end()) {
        return;
    }
    const std::string owner = owner_it->second;
    owner_by_player_lower_.erase(owner_it);

    const auto list_it = bindings_by_user_.find(owner);
    if (list_it != bindings_by_user_.end()) {
        auto& list = list_it->second;
        list.erase(std::remove_if(list.begin(), list.end(),
                                  [player](const std::string& item) {
                                      return equals_ignore_case(item, player);
                                  }),
                   list.end());
        if (list.empty()) {
            bindings_by_user_.erase(list_it);
        }
    }
}

void WhitelistService::load_state_if_present() {
    if (!state_file_.has_value()) {
        return;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(*state_file_, ec)) {
        return;
    }

    try {
        std::ifstream ifs(*state_file_, std::ios::in | std::ios::binary);
        if (!ifs.is_open()) {
            return;
        }
        nlohmann::json root;
        ifs >> root;
        if (!root.is_object()) {
            return;
        }

        std::lock_guard<std::mutex> lock(mutex_);
        if (const auto it = root.find("bindings"); it != root.end() && it->is_object()) {
            for (const auto& [user_key, arr] : it->items()) {
                if (!arr.is_array()) {
                    continue;
                }
                for (const auto& elem : arr) {
                    if (elem.is_string() && !elem.get<std::string>().empty()) {
                        record_binding_locked(user_key, elem.get<std::string>());
                    }
                }
            }
        }
        if (const auto it = root.find("pending"); it != root.end() && it->is_array()) {
            for (const auto& item : *it) {
                if (!item.is_object()) {
                    continue;
                }
                if (item.contains("channel") && item["channel"].is_string() &&
                    item.contains("userId") && item["userId"].is_string() &&
                    item.contains("player") && item["player"].is_string() &&
                    !item["player"].get<std::string>().empty()) {
                    const std::string player = item["player"].get<std::string>();
                    pending_by_player_lower_.emplace(
                        to_lower_ascii(player), PendingRequest{
                                                    .channel = item["channel"].get<std::string>(),
                                                    .user_id = item["userId"].get<std::string>(),
                                                    .player = player,
                                                });
                }
            }
        }
    } catch (const std::exception& ex) {
        logger_.warn(std::string("读取白名单绑定状态文件失败，将从空状态继续：") + ex.what());
    }
}

void WhitelistService::save_state_safely_locked() {
    if (!state_file_.has_value()) {
        return;
    }
    try {
        nlohmann::json root = nlohmann::json::object();
        nlohmann::json bindings_obj = nlohmann::json::object();
        for (const auto& [user_key, players] : bindings_by_user_) {
            bindings_obj[user_key] = players;
        }
        root["bindings"] = std::move(bindings_obj);

        nlohmann::json pending_arr = nlohmann::json::array();
        for (const auto& [_, req] : pending_by_player_lower_) {
            pending_arr.push_back({
                {"channel", req.channel},
                {"userId", req.user_id},
                {"player", req.player},
            });
        }
        root["pending"] = std::move(pending_arr);

        const auto parent = state_file_->parent_path();
        if (!parent.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(parent, ec);
        }
        std::ofstream ofs(*state_file_, std::ios::out | std::ios::binary | std::ios::trunc);
        if (ofs.is_open()) {
            const std::string serialized = root.dump(2);
            ofs.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
        }
    } catch (const std::exception& ex) {
        logger_.warn(std::string("保存白名单绑定状态文件失败：") + ex.what());
    }
}

std::string WhitelistService::to_lower_ascii(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

std::string WhitelistService::make_user_key(std::string_view channel, std::string_view user_id) {
    std::string key;
    key.reserve(channel.size() + 1U + user_id.size());
    key.append(channel);
    key.push_back(':');
    key.append(user_id);
    return key;
}

protocol::CommandResultBody WhitelistService::make_ok(std::vector<std::string> lines) {
    protocol::CommandResultOkBody ok{};
    ok.output = std::move(lines);
    return ok;
}

protocol::CommandResultBody WhitelistService::make_err(std::string message,
                                                       std::optional<std::string> code) {
    return protocol::ErrorBody{
        .error = std::move(message),
        .code = std::move(code),
    };
}

} // namespace kurobridge::purebe::core::business
