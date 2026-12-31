#include "newpipe/updater.hpp"

#include <array>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <nlohmann/json.hpp>
#ifdef __SWITCH__
#include <mbedtls/sha256.h>
#else
#include <openssl/evp.h>
#include <memory>
#endif

namespace newpipe::update {
namespace {
// The project's VERSION uses x.y.z or x.y.z-beta.n. A final release wins
// over every beta of the same version, regardless of GitHub publish order.
using Version = std::array<unsigned, 5>;
std::optional<Version> version(std::string text) {
    if (!text.empty() && text.front() == 'v') text.erase(0, 1);
    if (text.size() > 15) return {};
    Version result{};
    size_t pos = 0;
    auto number = [&](unsigned& out) {
        const size_t start = pos;
        while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9') {
            if (pos - start >= 9) return false;
            out = out * 10 + (text[pos++] - '0');
        }
        return pos > start;
    };
    for (int i = 0; i < 3; ++i) {
        if (i && (pos >= text.size() || text[pos++] != '.')) return {};
        if (!number(result[i])) return {};
    }
    if (pos == text.size()) {
        result[3] = 1;
    } else {
        if (text.compare(pos, 6, "-beta.") != 0) return {};
        pos += 6;
        if (!number(result[4]) || pos != text.size()) return {};
    }
    return result;
}

std::string digest_file(std::ifstream& file) {
    std::array<unsigned char, 32> hash{};
    std::array<char, 16384> buf{};
#ifdef __SWITCH__
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    bool ok = mbedtls_sha256_starts_ret(&ctx, 0) == 0;
#else
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> ctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    bool ok = ctx && EVP_DigestInit_ex(ctx.get(), EVP_sha256(), nullptr) == 1;
#endif
    while (ok && file) {
        file.read(buf.data(), buf.size());
        if (!file.gcount()) break;
#ifdef __SWITCH__
        ok = mbedtls_sha256_update_ret(&ctx,
            reinterpret_cast<const unsigned char*>(buf.data()), file.gcount()) == 0;
#else
        ok = EVP_DigestUpdate(ctx.get(), buf.data(), file.gcount()) == 1;
#endif
    }
#ifdef __SWITCH__
    ok = ok && mbedtls_sha256_finish_ret(&ctx, hash.data()) == 0;
    mbedtls_sha256_free(&ctx);
#else
    ok = ok && EVP_DigestFinal_ex(ctx.get(), hash.data(), nullptr) == 1;
#endif
    if (!ok || !file.eof() || file.bad()) return {};
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    for (auto b : hash) {
        result += hex[b >> 4];
        result += hex[b & 15];
    }
    return result;
}
} // namespace

bool safe_path(const std::string& path) {
    constexpr char name[] = "/switch_newpipe.nro";
    return path.size() >= sizeof(name) && path.size() < 740 &&
        path.rfind("sdmc:/switch/", 0) == 0 &&
        path.compare(path.size() - sizeof(name) + 1, sizeof(name) - 1, name) == 0 &&
        path.find_first_of(":\\", 5) == std::string::npos &&
        path.find("/.") == std::string::npos && path.find("//") == std::string::npos;
}

bool newer(const std::string& candidate, const std::string& current) {
    auto a = version(candidate), b = version(current);
    return a && b && *a > *b;
}

std::optional<Release> select_release(const std::string& json, bool beta) {
    const auto list = nlohmann::json::parse(json, nullptr, false);
    if (!list.is_array()) return {};
    std::optional<Release> best;
    for (const auto& entry : list) {
        try {
            const auto tag = entry.at("tag_name").get<std::string>();
            auto v = version(tag);
            if (!v || tag.front() != 'v' || entry.at("draft") != false ||
                (!beta && (entry.at("prerelease") != false || !(*v)[3])) ||
                (best && !newer(tag, best->tag))) continue;
            Release r{tag, {}, 0};
            bool sums = false;
            for (const auto& asset : entry.at("assets")) {
                if (asset.at("name") == "SHA256SUMS.txt") sums = true;
                if (asset.at("name") != "switch_newpipe.nro") continue;
                const auto d = asset.at("digest").get<std::string>();
                if (d.size() == 71 && d.rfind("sha256:", 0) == 0) r.digest = d.substr(7);
                r.size = asset.at("size").get<size_t>();
            }
            if (sums && !r.digest.empty() && r.size > 128 && r.size <= 128 * 1024 * 1024)
                best = r;
        } catch (const nlohmann::json::exception&) {
            continue;
        }
    }
    return best;
}

bool verify(const std::string& path, const Release& release, const std::string& sums) {
    std::istringstream lines(sums);
    std::string digest, name;
    bool matched = false;
    while (lines >> digest >> name)
        if (name == "switch_newpipe.nro" && digest == release.digest) matched = true;
    if (!matched || release.digest.size() != 64) return false;
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file || file.tellg() != static_cast<std::streamoff>(release.size)) return false;
    file.seekg(0x10);
    char magic[4];
    if (!file.read(magic, 4) || std::string(magic, 4) != "NRO0") return false;
    file.seekg(0);
    return digest_file(file) == release.digest;
}

// Caller has already verified the staged file. Keep the last working binary
// after success. If SD I/O fails during rollback, preserve .bak for recovery.
bool replace(const std::string& path) {
    const auto backup = path + ".bak", staged = path + ".download";
    if (!std::ifstream(path, std::ios::binary)) return false;
    const bool previous_backup = std::ifstream(backup, std::ios::binary).good();
    if (previous_backup && std::remove(backup.c_str())) return false;
    if (std::rename(path.c_str(), backup.c_str())) return false;
    if (!std::rename(staged.c_str(), path.c_str())) return true;
    std::rename(backup.c_str(), path.c_str());
    return false;
}
} // namespace newpipe::update
