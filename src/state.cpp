#include "state.hpp"

#include "file_io.hpp"
#include "json.hpp"
#include "manifest.hpp"

#include <fmt/format.h>

#include <system_error>

namespace cloud_sync {
namespace {

bool read_string(const json::Value* value, std::string& out) {
    if (value == nullptr || !value->is_string()) {
        return false;
    }
    out = value->as_string();
    return true;
}

} // namespace

const SyncStateEntry* SyncState::find(std::string_view file) const {
    const auto iter = files.find(file);
    return iter != files.end() ? &iter->second : nullptr;
}

void SyncState::set(std::string file, std::string sha256, std::string timestamp) {
    files[std::move(file)] = SyncStateEntry{std::move(sha256), std::move(timestamp)};
}

void SyncState::erase(std::string_view file) {
    const auto iter = files.find(file);
    if (iter != files.end()) {
        files.erase(iter);
    }
}

std::string SyncState::dump() const {
    json::Value root = json::Value::object();
    root.set("version", json::Value{kSyncStateVersion});

    json::Value list = json::Value::object();
    for (const auto& [file, entry] : files) {
        json::Value item = json::Value::object();
        item.set("sha256", json::Value{entry.sha256});
        if (!entry.synced_at.empty()) {
            item.set("synced_at", json::Value{entry.synced_at});
        }
        list.set(file, std::move(item));
    }
    root.set("files", std::move(list));
    return root.dump();
}

bool SyncState::load(const std::filesystem::path& path, std::string* error) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        if (ec) {
            if (error != nullptr) {
                *error = fmt::format(
                    "cannot check '{}': {}", path_to_utf8(path), ec.message());
            }
            return false;
        }
        *this = SyncState{};
        return true;
    }

    std::vector<uint8_t> bytes;
    if (!read_file(path, bytes, error)) {
        return false;
    }
    const std::string text{bytes.begin(), bytes.end()};
    if (!parse(text, *this, error)) {
        if (error != nullptr) {
            *error = fmt::format("{}: {}", path_to_utf8(path), *error);
        }
        return false;
    }
    return true;
}

bool SyncState::save(const std::filesystem::path& path, std::string* error) const {
    const std::string text = dump();
    const auto* begin = reinterpret_cast<const uint8_t*>(text.data());
    return write_file_atomic(path, std::span<const uint8_t>{begin, text.size()}, error);
}

bool SyncState::parse(std::string_view text, SyncState& out, std::string* error) {
    if (error != nullptr) {
        error->clear();
    }
    const auto fail = [error](std::string message) {
        if (error != nullptr) {
            *error = std::move(message);
        }
        return false;
    };

    json::Value root;
    std::string parse_error;
    if (!json::Value::parse(text, root, &parse_error)) {
        return fail(fmt::format("invalid JSON: {}", parse_error));
    }
    if (!root.is_object()) {
        return fail("the root value is not an object");
    }

    int64_t version = kSyncStateVersion;
    if (const auto* value = root.find("version"); value != nullptr) {
        if (!value->is_integer()) {
            return fail("'version' is not an integer");
        }
        version = value->as_int();
    }
    if (version != kSyncStateVersion) {
        return fail(fmt::format("unsupported state version {}", version));
    }

    SyncState parsed;
    parsed.version = version;

    const auto* files = root.find("files");
    if (files != nullptr) {
        if (!files->is_object()) {
            return fail("'files' is not an object");
        }
        for (const auto& [file, item] : files->members()) {
            if (!is_safe_save_filename(file)) {
                return fail(fmt::format("unsafe save file name '{}'", file));
            }
            if (!item.is_object()) {
                return fail(fmt::format("'{}' is not an object", file));
            }
            SyncStateEntry entry;
            if (!read_string(item.find("sha256"), entry.sha256) ||
                !is_sha256_hex(entry.sha256)) {
                return fail(fmt::format("'{}' has no valid sha256", file));
            }
            read_string(item.find("synced_at"), entry.synced_at);
            parsed.files.emplace(file, std::move(entry));
        }
    }

    out = std::move(parsed);
    return true;
}

} // namespace cloud_sync
