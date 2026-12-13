#include "manifest.hpp"

#include "card.hpp"
#include "json.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>

namespace cloud_sync {
namespace {

std::string lowercase(std::string_view value) {
    std::string out{value};
    for (char& character : out) {
        character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    }
    return out;
}

bool read_string(const json::Value* value, std::string& out) {
    if (value == nullptr || !value->is_string()) {
        return false;
    }
    out = value->as_string();
    return true;
}

} // namespace

const ManifestEntry* Manifest::find(std::string_view file) const {
    for (const auto& entry : saves) {
        if (entry.file == file) {
            return &entry;
        }
    }
    return nullptr;
}

ManifestEntry* Manifest::find(std::string_view file) {
    for (auto& entry : saves) {
        if (entry.file == file) {
            return &entry;
        }
    }
    return nullptr;
}

void Manifest::upsert(ManifestEntry entry) {
    if (auto* existing = find(entry.file); existing != nullptr) {
        *existing = std::move(entry);
    } else {
        saves.push_back(std::move(entry));
    }
}

std::string Manifest::dump() const {
    std::vector<const ManifestEntry*> sorted;
    sorted.reserve(saves.size());
    for (const auto& entry : saves) {
        sorted.push_back(&entry);
    }
    std::sort(sorted.begin(), sorted.end(),
        [](const ManifestEntry* left, const ManifestEntry* right) {
            return left->file < right->file;
        });

    json::Value root = json::Value::object();
    root.set("version", json::Value{kManifestVersion});

    json::Value list = json::Value::array();
    for (const auto* entry : sorted) {
        json::Value item = json::Value::object();
        item.set("file", json::Value{entry->file});
        item.set("game", json::Value{entry->game});
        item.set("size", json::Value{static_cast<int64_t>(entry->size)});
        item.set("sha256", json::Value{entry->sha256});
        if (!entry->updated_at.empty()) {
            item.set("updated_at", json::Value{entry->updated_at});
        }
        list.push(std::move(item));
    }
    root.set("saves", std::move(list));
    return root.dump();
}

bool Manifest::parse(std::string_view text, Manifest& out, std::string* error) {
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

    int64_t version = kManifestVersion;
    if (const auto* value = root.find("version"); value != nullptr) {
        if (!value->is_integer()) {
            return fail("'version' is not an integer");
        }
        version = value->as_int();
    }
    if (version != kManifestVersion) {
        return fail(fmt::format(
            "unsupported manifest version {} (this build understands {})", version, kManifestVersion));
    }

    Manifest parsed;
    parsed.version = version;

    const auto* saves = root.find("saves");
    if (saves != nullptr) {
        if (!saves->is_array()) {
            return fail("'saves' is not an array");
        }
        for (const auto& item : saves->items()) {
            if (!item.is_object()) {
                return fail("a 'saves' entry is not an object");
            }

            ManifestEntry entry;
            if (!read_string(item.find("file"), entry.file) || entry.file.empty()) {
                return fail("a 'saves' entry has no file name");
            }
            if (!is_safe_save_filename(entry.file)) {
                return fail(fmt::format("unsafe save file name '{}'", entry.file));
            }
            if (!read_string(item.find("game"), entry.game) || entry.game.size() != 4) {
                return fail(fmt::format("'{}' has no valid game id", entry.file));
            }
            const auto* size = item.find("size");
            if (size == nullptr || !size->is_integer() || size->as_int() <= 0) {
                return fail(fmt::format("'{}' has no valid size", entry.file));
            }
            entry.size = static_cast<uint64_t>(size->as_int());
            if (!read_string(item.find("sha256"), entry.sha256) ||
                !is_sha256_hex(entry.sha256)) {
                return fail(fmt::format("'{}' has no valid sha256", entry.file));
            }
            entry.sha256 = lowercase(entry.sha256);
            read_string(item.find("updated_at"), entry.updated_at);

            if (parsed.find(entry.file) != nullptr) {
                return fail(fmt::format("'{}' appears more than once", entry.file));
            }
            parsed.saves.push_back(std::move(entry));
        }
    }

    out = std::move(parsed);
    return true;
}

std::string save_repo_path(std::string_view filename) {
    return fmt::format("{}{}", kSavesFolder, filename);
}

bool is_sha256_hex(std::string_view value) {
    if (value.size() != 64) {
        return false;
    }
    for (const char character : value) {
        const auto byte = static_cast<unsigned char>(character);
        if (!std::isxdigit(byte)) {
            return false;
        }
    }
    return true;
}

bool is_safe_save_filename(std::string_view filename) {
    if (!is_gci_filename(filename)) {
        return false;
    }
    return filename.find('/') == std::string_view::npos &&
           filename.find('\\') == std::string_view::npos;
}

} // namespace cloud_sync
