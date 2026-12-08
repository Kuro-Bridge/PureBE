#include "kurobridge/purebe/core/business/whitelist_service.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>
#include <utility>

namespace kurobridge::purebe::core::business {

namespace {

std::vector<std::string> split_whitespace(std::string_view text) {
    std::vector<std::string> tokens;
    std::size_t i = 0;
    const std::size_t n = text.size();
    while (i < n) {
        while (i < n && std::isspace(static_cast<unsigned char>(text[i])) != 0) {
            ++i;
        }
        const std::size_t start = i;
        while (i < n && std::isspace(static_cast<unsigned char>(text[i])) == 0) {
            ++i;
        }
        if (i > start) {
            tokens.emplace_back(text.substr(start, i - start));
        }
    }
    return tokens;
}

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

std::string join_strings(const std::vector<std::string>& items, std::string_view sep) {
    std::string out;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0U) {
            out.append(sep);
        }
        out.append(items[i]);
    }
    return out;
}

} // namespace

WhitelistService::WhitelistService(PlatformAdapter& adapter, WhitelistConfig config,
                                   server::KbLogger& logger,
                                   std::optional<std::filesystem::path> state_file)
    : adapter_(adapter), logger_(logger), state_file_(std::move(state_file)),
      config_(std::move(config)),
      username_pattern_(config_.username_regex, std::regex::ECMAScript) {
    load_state_if_present();
}

void WhitelistService::update_config(const WhitelistConfig& next_config) {
    std::lock_guard<std::mutex> lock(mutex_);
    config_ = next_config;
    username_pattern_ = std::regex(config_.username_regex, std::regex::ECMAScript);
}

std::optional<protocol::CommandResultBody>
WhitelistService::try_handle(const protocol::CommandBody& body, const AdminTable& admins,
                             bool channel_bound) {
    const std::string normalized = AdminTable::normalize_command(body.command);
    if (normalized.empty()) {
        return std::nullopt;
    }

    const auto tokens = split_whitespace(normalized);
    if (tokens.empty()) {
        return std::nullopt;
    }

    std::size_t idx = 0;
    bool explicit_prefix = false;
    if (tokens.size() >= 2U && equals_ignore_case(tokens[0], "kb") &&
        equals_ignore_case(tokens[1], "whitelist")) {
        idx = 2U;
        explicit_prefix = true;
    } else if (equals_ignore_case(tokens[0], "whitelist")) {
        idx = 1U;
    } else {
        return std::nullopt;
    }

    if (idx >= tokens.size()) {
        if (explicit_prefix) {
            return make_err("用法：kb whitelist "
                            "<bind|unbind|me|list|add|remove|pending|approve|reject> [玩家名]");
        }
        return std::nullopt;
    }

    const std::string sub = to_lower_ascii(tokens[idx]);
    const bool is_self_service = (sub == "bind" || sub == "unbind" || sub == "me");
    const bool is_approval = (sub == "pending" || sub == "approve" || sub == "reject");
    const bool is_standard = (sub == "list" || sub == "add" || sub == "remove");

    if (!is_self_service && !is_approval && !is_standard) {
        return std::nullopt;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!config_.enabled && !config_.self_service && !explicit_prefix && is_standard) {
            // 白名单服务未启用时，原生 whitelist list/add/remove 回退常规命令通道。
            return std::nullopt;
        }
    }

    const std::optional<std::string_view> arg =
        (idx + 1U < tokens.size()) ? std::optional<std::string_view>(tokens[idx + 1U])
                                   : std::nullopt;
    const bool has_extra_args = (idx + 2U < tokens.size());

    if (is_self_service) {
        return handle_self_service(sub, arg, has_extra_args, body.source.channel,
                                   body.source.user_id, admins, channel_bound);
    }

    // approval / standard 均走统一 AdminTable 权限判定。
    if (!admins.can_execute(body.source.channel, body.source.user_id, normalized, channel_bound)) {
        logger_.warn("白名单管理命令被拒绝：channel=" + body.source.channel +
                     " userId=" + body.source.user_id + " command=" + body.command);
        return make_err("forbidden", std::string(protocol::ErrorCodes::kForbidden));
    }

    if (is_approval) {
        return handle_approval(sub, arg, has_extra_args);
    }
    return handle_standard(sub, arg, has_extra_args);
}

protocol::CommandResultBody
WhitelistService::handle_self_service(std::string_view sub, std::optional<std::string_view> arg,
                                      bool has_extra_args, std::string_view channel,
                                      std::string_view user_id, const AdminTable& admins,
                                      bool channel_bound) {
    if (!channel_bound && !admins.is_privileged(channel, user_id)) {
        logger_.warn("未绑定频道尝试自助白名单操作被拒绝：channel=" + std::string(channel) +
                     " userId=" + std::string(user_id));
        return make_err("forbidden", std::string(protocol::ErrorCodes::kForbidden));
    }

    bool self_service_on = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        self_service_on = config_.self_service;
    }
    if (!self_service_on) {
        return make_err("白名单自助绑定未开启");
    }

    if (sub == "me") {
        return handle_me(channel, user_id);
    }
    if (sub == "bind") {
        if (!arg.has_value() || has_extra_args) {
            return make_err("用法：whitelist bind <玩家名>");
        }
        return handle_bind(channel, user_id, *arg);
    }

    // unbind
    if (has_extra_args) {
        return make_err("用法：whitelist unbind [玩家名]");
    }
    return handle_unbind(channel, user_id, arg);
}

protocol::CommandResultBody WhitelistService::handle_me(std::string_view channel,
                                                        std::string_view user_id) const {
    const std::string user_key = make_user_key(channel, user_id);
    std::vector<std::string> lines;

    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = bindings_by_user_.find(user_key);
    if (it == bindings_by_user_.end() || it->second.empty()) {
        lines.emplace_back("已绑定白名单：无");
    } else {
        lines.emplace_back("已绑定白名单：" + join_strings(it->second, ", "));
    }

    std::vector<std::string> pending;
    for (const auto& [_, req] : pending_by_player_lower_) {
        if (make_user_key(req.channel, req.user_id) == user_key) {
            pending.push_back(req.player);
        }
    }
    if (!pending.empty()) {
        lines.emplace_back("待审批申请：" + join_strings(pending, ", "));
    }
    return make_ok(std::move(lines));
}

protocol::CommandResultBody WhitelistService::handle_bind(std::string_view channel,
                                                          std::string_view user_id,
                                                          std::string_view player) {
    const std::string user_key = make_user_key(channel, user_id);
    const std::string player_str(player);
    const std::string player_lower = to_lower_ascii(player);

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!is_valid_username(player)) {
            return make_err("非法玩家名：" + player_str);
        }

        if (const auto owner_it = owner_by_player_lower_.find(player_lower);
            owner_it != owner_by_player_lower_.end()) {
            if (owner_it->second == user_key) {
                return make_err("你已绑定该玩家：" + player_str);
            }
            return make_err("玩家 " + player_str + " 已被其他用户绑定");
        }

        const auto bound_it = bindings_by_user_.find(user_key);
        const std::size_t bound_count =
            (bound_it == bindings_by_user_.end()) ? 0U : bound_it->second.size();
        if (config_.max_bindings_per_user > 0U &&
            bound_count >= static_cast<std::size_t>(config_.max_bindings_per_user)) {
            return make_err("已达到最大绑定数量上限（" +
                            std::to_string(config_.max_bindings_per_user) +
                            "），请先解绑或联系管理员");
        }

        if (config_.require_approval) {
            if (pending_by_player_lower_.find(player_lower) != pending_by_player_lower_.end()) {
                return make_err("玩家 " + player_str + " 已有待审批的白名单申请");
            }
            pending_by_player_lower_.emplace(player_lower, PendingRequest{
                                                               .channel = std::string(channel),
                                                               .user_id = std::string(user_id),
                                                               .player = player_str,
                                                           });
            save_state_safely_locked();
            return make_ok({"已提交白名单申请：" + player_str + "，等待管理员审批"});
        }
    }

    const CommandResult result = adapter_.whitelist_add(player_str);
    if (!result.success) {
        return make_err("白名单添加失败：" + (result.output.empty() ? "未知错误" : result.output));
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        record_binding_locked(user_key, player_str);
        save_state_safely_locked();
    }
    return make_ok({"已自助绑定白名单：" + player_str});
}

protocol::CommandResultBody
WhitelistService::handle_unbind(std::string_view channel, std::string_view user_id,
                                std::optional<std::string_view> requested_player) {
    const std::string user_key = make_user_key(channel, user_id);
    std::string target_player;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = bindings_by_user_.find(user_key);
        if (it == bindings_by_user_.end() || it->second.empty()) {
            return make_err("未找到你的白名单绑定记录");
        }
        if (!requested_player.has_value()) {
            if (it->second.size() > 1U) {
                return make_err("你绑定了多个账号，请指定玩家名：whitelist unbind <玩家名>");
            }
            target_player = it->second.front();
        } else {
            bool found = false;
            for (const auto& existing : it->second) {
                if (equals_ignore_case(existing, *requested_player)) {
                    target_player = existing;
                    found = true;
                    break;
                }
            }
            if (!found) {
                return make_err("你未绑定玩家：" + std::string(*requested_player));
            }
        }
    }

    const CommandResult result = adapter_.whitelist_remove(target_player);
    if (!result.success) {
        return make_err("白名单移除失败：" + (result.output.empty() ? "未知错误" : result.output));
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        remove_player_record_locked(target_player);
        save_state_safely_locked();
    }
    return make_ok({"已解除白名单绑定：" + target_player});
}

protocol::CommandResultBody WhitelistService::handle_approval(std::string_view sub,
                                                              std::optional<std::string_view> arg,
                                                              bool has_extra_args) {
    if (sub == "pending") {
        std::vector<std::string> lines;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (const auto& [_, req] : pending_by_player_lower_) {
                lines.push_back(req.player + " (channel=" + req.channel + ", user=" + req.user_id +
                                ")");
            }
        }
        if (lines.empty()) {
            return make_ok({"当前无待审批的白名单申请"});
        }
        return make_ok(std::move(lines));
    }

    if (!arg.has_value() || has_extra_args) {
        return make_err("用法：whitelist " + std::string(sub) + " <玩家名>");
    }

    const std::string player_lower = to_lower_ascii(*arg);
    if (sub == "reject") {
        std::string removed_player;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto it = pending_by_player_lower_.find(player_lower);
            if (it == pending_by_player_lower_.end()) {
                return make_err("未找到待审批的白名单申请：" + std::string(*arg));
            }
            removed_player = it->second.player;
            pending_by_player_lower_.erase(it);
            save_state_safely_locked();
        }
        return make_ok({"已拒绝白名单申请：" + removed_player});
    }

    // approve
    PendingRequest req{};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = pending_by_player_lower_.find(player_lower);
        if (it == pending_by_player_lower_.end()) {
            return make_err("未找到待审批的白名单申请：" + std::string(*arg));
        }
        req = it->second;
    }

    const CommandResult result = adapter_.whitelist_add(req.player);
    if (!result.success) {
        return make_err("白名单添加失败：" + (result.output.empty() ? "未知错误" : result.output));
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        pending_by_player_lower_.erase(player_lower);
        record_binding_locked(make_user_key(req.channel, req.user_id), req.player);
        save_state_safely_locked();
    }
    return make_ok({"已审批通过并添加白名单：" + req.player});
}

protocol::CommandResultBody WhitelistService::handle_standard(std::string_view sub,
                                                              std::optional<std::string_view> arg,
                                                              bool has_extra_args) {
    if (sub == "list") {
        auto lines = adapter_.whitelist_list();
        if (lines.empty()) {
            return make_ok({"当前白名单为空"});
        }
        return make_ok(std::move(lines));
    }

    if (!arg.has_value() || has_extra_args) {
        return make_err("用法：whitelist " + std::string(sub) + " <玩家名>");
    }

    const std::string player_str(*arg);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!is_valid_username(player_str)) {
            return make_err("非法玩家名：" + player_str);
        }
    }

    if (sub == "add") {
        const CommandResult result = adapter_.whitelist_add(player_str);
        if (!result.success) {
            return make_err("白名单添加失败：" +
                            (result.output.empty() ? "未知错误" : result.output));
        }
        return make_ok({"已添加白名单：" + player_str});
    }

    // remove
    const CommandResult result = adapter_.whitelist_remove(player_str);
    if (!result.success) {
        return make_err("白名单移除失败：" + (result.output.empty() ? "未知错误" : result.output));
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        remove_player_record_locked(player_str);
        pending_by_player_lower_.erase(to_lower_ascii(player_str));
        save_state_safely_locked();
    }
    return make_ok({"已移除白名单：" + player_str});
}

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
