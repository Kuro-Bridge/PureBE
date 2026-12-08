#include "kurobridge/purebe/core/protocol/frame.hpp"
#include "kurobridge/purebe/core/protocol/protocol_versions.hpp"
#include "test_util.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

// 轻量无依赖 SHA-256 实现（FIPS 180-4），仅用于金样本 SHA256SUMS 完整性校验。
class Sha256 {
  public:
    void update(const std::uint8_t* data, std::size_t len) noexcept {
        for (std::size_t i = 0; i < len; ++i) {
            buffer_[buffer_len_++] = data[i];
            if (buffer_len_ == 64) {
                transform(buffer_.data());
                bit_len_ += 512;
                buffer_len_ = 0;
            }
        }
    }

    void update(std::string_view text) noexcept {
        update(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    }

    [[nodiscard]] std::string final_hex() noexcept {
        const std::uint64_t total_bits = bit_len_ + static_cast<std::uint64_t>(buffer_len_) * 8U;

        buffer_[buffer_len_++] = 0x80U;
        if (buffer_len_ > 56) {
            while (buffer_len_ < 64) {
                buffer_[buffer_len_++] = 0x00U;
            }
            transform(buffer_.data());
            buffer_len_ = 0;
        }
        while (buffer_len_ < 56) {
            buffer_[buffer_len_++] = 0x00U;
        }
        for (int i = 7; i >= 0; --i) {
            buffer_[buffer_len_++] =
                static_cast<std::uint8_t>((total_bits >> (static_cast<unsigned>(i) * 8U)) & 0xFFU);
        }
        transform(buffer_.data());

        static constexpr char kHex[] = "0123456789abcdef";
        std::string hex;
        hex.reserve(64);
        for (const std::uint32_t word : state_) {
            for (int shift = 28; shift >= 0; shift -= 4) {
                hex.push_back(kHex[(word >> static_cast<unsigned>(shift)) & 0x0FU]);
            }
        }
        return hex;
    }

  private:
    static constexpr std::array<std::uint32_t, 64> kRoundConstants = {
        0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U,
        0xab1c5ed5U, 0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU,
        0x9bdc06a7U, 0xc19bf174U, 0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU,
        0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU, 0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
        0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U, 0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU,
        0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U, 0xa2bfe8a1U, 0xa81a664bU,
        0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U, 0x19a4c116U,
        0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
        0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U,
        0xc67178f2U,
    };

    static constexpr std::uint32_t rotr(std::uint32_t value, unsigned shift) noexcept {
        return (value >> shift) | (value << (32U - shift));
    }

    void transform(const std::uint8_t block[64]) noexcept {
        std::array<std::uint32_t, 64> w{};
        for (std::size_t i = 0; i < 16; ++i) {
            w[i] = (static_cast<std::uint32_t>(block[i * 4]) << 24U) |
                   (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16U) |
                   (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8U) |
                   static_cast<std::uint32_t>(block[i * 4 + 3]);
        }
        for (std::size_t i = 16; i < 64; ++i) {
            const std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3U);
            const std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10U);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }

        std::uint32_t a = state_[0];
        std::uint32_t b = state_[1];
        std::uint32_t c = state_[2];
        std::uint32_t d = state_[3];
        std::uint32_t e = state_[4];
        std::uint32_t f = state_[5];
        std::uint32_t g = state_[6];
        std::uint32_t h = state_[7];

        for (std::size_t i = 0; i < 64; ++i) {
            const std::uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t temp1 = h + s1 + ch + kRoundConstants[i] + w[i];
            const std::uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = s0 + maj;

            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }

        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
        state_[5] += f;
        state_[6] += g;
        state_[7] += h;
    }

    std::array<std::uint32_t, 8> state_ = {
        0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
        0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U,
    };
    std::array<std::uint8_t, 64> buffer_{};
    std::size_t buffer_len_ = 0;
    std::uint64_t bit_len_ = 0;
};

std::string sha256_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    PUREBE_ASSERT(in.is_open());

    Sha256 hasher;
    std::array<char, 8192> chunk{};
    while (in.good()) {
        in.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
        const auto got = in.gcount();
        if (got > 0) {
            hasher.update(reinterpret_cast<const std::uint8_t*>(chunk.data()),
                          static_cast<std::size_t>(got));
        }
    }
    return hasher.final_hex();
}

std::string read_text_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    PUREBE_ASSERT(in.is_open());
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

std::string to_lower_ascii(std::string_view input) {
    std::string out(input);
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

std::string trim_ascii(std::string_view input) {
    std::size_t begin = 0;
    while (begin < input.size() && std::isspace(static_cast<unsigned char>(input[begin])) != 0) {
        ++begin;
    }
    std::size_t end = input.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(input[end - 1])) != 0) {
        --end;
    }
    return std::string(input.substr(begin, end - begin));
}

void verify_sha256_self_test() {
    {
        Sha256 hasher;
        PUREBE_ASSERT(hasher.final_hex() ==
                      "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    }
    {
        Sha256 hasher;
        hasher.update("abc");
        PUREBE_ASSERT(hasher.final_hex() ==
                      "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    }
}

void validate_by_direction(std::string_view dir,
                           const kurobridge::purebe::core::protocol::Frame& frame) {
    using namespace kurobridge::purebe::core::protocol;
    if (dir == "peer->server") {
        InboundFrames::validate(frame);
        return;
    }
    if (dir == "server->peer") {
        OutboundFrames::validate(frame);
        return;
    }
    PUREBE_ASSERT(false && "未知 dir");
}

std::size_t replay_fixture_file(const std::filesystem::path& file_path) {
    using namespace kurobridge::purebe::core::protocol;

    const auto content = read_text_file(file_path);
    const auto fixture = nlohmann::json::parse(content);
    PUREBE_ASSERT(fixture.is_object());

    // 元字段校验
    PUREBE_ASSERT(fixture.contains("name") && fixture["name"].is_string() &&
                  !fixture["name"].get_ref<const std::string&>().empty());
    PUREBE_ASSERT(fixture.contains("note") && fixture["note"].is_string() &&
                  !fixture["note"].get_ref<const std::string&>().empty());
    PUREBE_ASSERT(fixture.contains("source") && fixture["source"].is_string() &&
                  !fixture["source"].get_ref<const std::string&>().empty());
    PUREBE_ASSERT(fixture.contains("frames") && fixture["frames"].is_array() &&
                  !fixture["frames"].empty());
    PUREBE_ASSERT(fixture.contains("expect") && fixture["expect"].is_object());

    const auto& expect = fixture["expect"];
    PUREBE_ASSERT(expect.contains("schema") && expect["schema"].is_string());
    const auto& schema = expect["schema"].get_ref<const std::string&>();
    PUREBE_ASSERT(schema == "accept" || schema == "reject");

    // 声明一致性：reject 必须声明 reject.stage，accept 不得声明
    const bool has_reject = expect.contains("reject");
    std::string stage;
    if (schema == "reject") {
        PUREBE_ASSERT(has_reject && expect["reject"].is_object());
        PUREBE_ASSERT(expect["reject"].contains("stage") && expect["reject"]["stage"].is_string());
        stage = expect["reject"]["stage"].get<std::string>();
        PUREBE_ASSERT(stage == "wire" || stage == "dispatch");
    } else {
        PUREBE_ASSERT(!has_reject);
    }

    // behavior.reply 引用校验
    PUREBE_ASSERT(expect.contains("behavior") && expect["behavior"].is_object());
    const auto& behavior = expect["behavior"];
    PUREBE_ASSERT(behavior.contains("reply"));
    if (!behavior["reply"].is_null()) {
        PUREBE_ASSERT(behavior["reply"].is_string());
        const auto& reply_ref = behavior["reply"].get_ref<const std::string&>();
        PUREBE_ASSERT(reply_ref.starts_with("frames[") && reply_ref.ends_with("]"));
        const auto index_str = reply_ref.substr(7, reply_ref.size() - 8);
        const auto index = static_cast<std::size_t>(std::stoull(index_str));
        PUREBE_ASSERT(index < fixture["frames"].size());
    }

    // 逐帧三分支回放
    std::size_t frame_count = 0;
    for (const auto& entry : fixture["frames"]) {
        PUREBE_ASSERT(entry.is_object());
        PUREBE_ASSERT(entry.contains("dir") && entry["dir"].is_string());
        PUREBE_ASSERT(entry.contains("frame"));
        const auto& dir = entry["dir"].get_ref<const std::string&>();
        const auto wire = entry["frame"].dump();

        if (schema == "accept") {
            const Frame parsed = FrameCodec::parse_wire(wire);
            validate_by_direction(dir, parsed);
        } else if (stage == "wire") {
            bool threw_wire = false;
            try {
                (void)FrameCodec::parse_wire(wire);
            } catch (const WireFormatException&) {
                threw_wire = true;
            }
            PUREBE_ASSERT(threw_wire);
        } else {
            const Frame parsed = FrameCodec::parse_wire(wire);
            bool threw_validation = false;
            try {
                validate_by_direction(dir, parsed);
            } catch (const FrameValidationException&) {
                threw_validation = true;
            }
            PUREBE_ASSERT(threw_validation);
        }
        ++frame_count;
    }

    return frame_count;
}

} // namespace

int main() {
    using namespace kurobridge::purebe::core::protocol;
    namespace fs = std::filesystem;

    verify_sha256_self_test();

    // 守卫 3：目录名由 ProtocolVersions::fixture_dir_name() 机械推导且必须存在
    const fs::path fixture_root =
        fs::path(PUREBE_FIXTURE_ROOT) / ProtocolVersions::fixture_dir_name();
    PUREBE_ASSERT(fs::exists(fixture_root) && fs::is_directory(fixture_root));

    // 守卫 1：解析 SHA256SUMS 并校验每个文件存在且 SHA-256 完全匹配
    const fs::path sums_path = fixture_root / "SHA256SUMS";
    PUREBE_ASSERT(fs::exists(sums_path) && fs::is_regular_file(sums_path));

    std::map<std::string, std::string> manifest;
    {
        std::ifstream in(sums_path);
        PUREBE_ASSERT(in.is_open());
        std::string line;
        while (std::getline(in, line)) {
            const auto trimmed = trim_ascii(line);
            if (trimmed.empty()) {
                continue;
            }
            const auto split_pos = trimmed.find_first_of(" \t");
            PUREBE_ASSERT(split_pos != std::string::npos);
            const auto expected_hash = to_lower_ascii(trimmed.substr(0, split_pos));
            const auto rel_path = trim_ascii(trimmed.substr(split_pos + 1));
            PUREBE_ASSERT(expected_hash.size() == 64);
            PUREBE_ASSERT(!rel_path.empty());
            manifest.emplace(rel_path, expected_hash);
        }
    }
    PUREBE_ASSERT(!manifest.empty());

    // 守卫 2：集合一致性（SHA256SUMS 清单 == 目录下实际全部 *.json 相对路径集合）
    std::set<std::string> actual_files;
    for (const auto& entry : fs::recursive_directory_iterator(fixture_root)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        if (entry.path().extension() == ".json") {
            const auto rel = fs::relative(entry.path(), fixture_root).generic_string();
            actual_files.insert(rel);
        }
    }

    std::set<std::string> manifest_files;
    for (const auto& [rel, expected_hash] : manifest) {
        manifest_files.insert(rel);
        const fs::path target = fixture_root / fs::path(rel);
        PUREBE_ASSERT(fs::exists(target) && fs::is_regular_file(target));
        const auto actual_hash = sha256_file(target);
        if (actual_hash != expected_hash) {
            std::cerr << "[FAIL] SHA-256 不一致: " << rel << " 期望=" << expected_hash
                      << " 实际=" << actual_hash << "\n";
            return 1;
        }
    }
    PUREBE_ASSERT(manifest_files == actual_files);

    // 全量回放 frames/、handshake/、tolerance/ 下的全部金样本
    std::size_t total_fixtures = 0;
    std::size_t total_frames = 0;
    for (const auto& rel : actual_files) {
        total_frames += replay_fixture_file(fixture_root / fs::path(rel));
        ++total_fixtures;
    }

    std::cout << "[PASS] 金样本守卫与全量回放通过：目录=" << ProtocolVersions::fixture_dir_name()
              << "，样本数=" << total_fixtures << "，总帧数=" << total_frames << "\n";
    return 0;
}
