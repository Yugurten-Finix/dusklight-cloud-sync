#include "github.hpp"

#include "base64.hpp"
#include "json.hpp"
#include "manifest.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <string>
#include <utility>

namespace cloud_sync::github {
namespace {

constexpr const char* kApiBase = "https://api.github.com";
constexpr const char* kApiVersion = "2022-11-28";
constexpr uint32_t kConnectTimeoutMs = 15000;
constexpr uint32_t kIdleTimeoutMs = 20000;
constexpr uint32_t kTotalTimeoutMs = 90000;
constexpr const char* kGraphqlQuery =
    "mutation($input:CreateCommitOnBranchInput!)"
    "{createCommitOnBranch(input:$input){commit{oid}}}";

std::string body_text(const mods::http::Response& response) {
    return std::string{response.body.begin(), response.body.end()};
}

std::string truncate(std::string text) {
    text.erase(std::remove(text.begin(), text.end(), '\n'), text.end());
    constexpr size_t kMax = 240;
    if (text.size() > kMax) {
        text.resize(kMax);
        text += "...";
    }
    return text;
}

std::string api_message(const mods::http::Response& response) {
    if (response.body.empty()) {
        return {};
    }
    json::Value root;
    std::string error;
    if (!json::Value::parse(body_text(response), root, &error) || !root.is_object()) {
        return {};
    }
    if (const auto* value = root.find("message"); value != nullptr && value->is_string()) {
        return truncate(value->as_string());
    }
    if (const auto* errors = root.find("errors"); errors != nullptr && errors->is_array() &&
                                                    !errors->items().empty()) {
        const auto& first = errors->items().front();
        if (first.is_object()) {
            if (const auto* value = first.find("message");
                value != nullptr && value->is_string()) {
                return truncate(value->as_string());
            }
        }
    }
    return {};
}

std::string transport_error(const mods::http::Response& response, std::string_view action) {
    const char* reason = "network error";
    switch (response.error) {
    case HTTP_ERROR_INVALID_URL:
        reason = "invalid URL";
        break;
    case HTTP_ERROR_UNSUPPORTED_SCHEME:
        reason = "unsupported URL scheme";
        break;
    case HTTP_ERROR_TIMEOUT:
        reason = "the request timed out";
        break;
    case HTTP_ERROR_TOO_LARGE:
        reason = "the response was too large";
        break;
    case HTTP_ERROR_CANCELED:
        reason = "the request was cancelled";
        break;
    case HTTP_ERROR_IO:
        reason = "the response could not be read";
        break;
    case HTTP_ERROR_NETWORK:
    case HTTP_ERROR_NONE:
        break;
    }

    if (!response.errorMessage.empty()) {
        return fmt::format("{} failed: {}", action, truncate(response.errorMessage));
    }
    return fmt::format("{} failed: {}", action, reason);
}

std::string describe_http(const mods::http::Response& response, std::string_view action) {
    if (response.error != HTTP_ERROR_NONE) {
        return transport_error(response, action);
    }

    const std::string detail = api_message(response);
    const auto with_detail = [&](std::string message) {
        return detail.empty() ? message : fmt::format("{} ({})", message, detail);
    };

    switch (response.statusCode) {
    case 401:
        return fmt::format("{} failed: GitHub rejected the access token", action);
    case 403: {
        const std::string* remaining = response.header("x-ratelimit-remaining");
        if (remaining != nullptr && *remaining == "0") {
            return fmt::format("{} failed: the GitHub API rate limit was reached", action);
        }
        return fmt::format(
            "{} failed: access denied (the token needs read and write access to repository contents)",
            action);
    }
    case 404:
        return fmt::format(
            "{} failed: not found (check the repository owner, name, branch and token access)",
            action);
    case 409:
        return fmt::format("{} failed: the branch changed during the request", action);
    case 422:
        return with_detail(fmt::format("{} failed: GitHub rejected the request", action));
    case 429:
        return fmt::format("{} failed: too many requests", action);
    default:
        if (response.statusCode >= 500) {
            return fmt::format(
                "{} failed: GitHub is unavailable (HTTP {})", action, response.statusCode);
        }
        return with_detail(
            fmt::format("{} failed: GitHub returned HTTP {}", action, response.statusCode));
    }
}

bool is_commit_oid(std::string_view value) {
    if (value.size() != 40) {
        return false;
    }
    return std::all_of(value.begin(), value.end(), [](char character) {
        return std::isxdigit(static_cast<unsigned char>(character)) != 0;
    });
}

bool looks_like_conflict(std::string_view message) {
    std::string lower{message};
    std::transform(lower.begin(), lower.end(), lower.begin(), [](char character) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    });
    return lower.find("expected") != std::string::npos ||
           lower.find("head") != std::string::npos ||
           lower.find("does not match") != std::string::npos ||
           lower.find("was updated") != std::string::npos;
}

} // namespace

bool Credentials::complete() const {
    return !owner.empty() && !repo.empty() && !branch.empty() && !token.empty();
}

std::string Credentials::slug() const {
    return fmt::format("{}/{}", owner, repo);
}

std::string encode_segment(std::string_view value) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size());
    for (const char character : value) {
        const auto byte = static_cast<unsigned char>(character);
        const bool unreserved = (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') ||
                                (byte >= '0' && byte <= '9') || byte == '-' || byte == '.' ||
                                byte == '_' || byte == '~';
        if (unreserved) {
            out.push_back(character);
        } else {
            out.push_back('%');
            out.push_back(kHex[byte >> 4]);
            out.push_back(kHex[byte & 0x0F]);
        }
    }
    return out;
}

std::string encode_path(std::string_view path) {
    std::string out;
    size_t start = 0;
    while (start <= path.size()) {
        const size_t slash = path.find('/', start);
        const size_t end = slash == std::string_view::npos ? path.size() : slash;
        if (!out.empty()) {
            out.push_back('/');
        }
        out += encode_segment(path.substr(start, end - start));
        if (slash == std::string_view::npos) {
            break;
        }
        start = slash + 1;
    }
    return out;
}

void Client::reset(Credentials credentials) {
    cancel();
    m_credentials = std::move(credentials);
}

void Client::send(mods::http::Request request, std::function<void(mods::http::Response)> callback) {
    request.headers.push_back({"Authorization", fmt::format("Bearer {}", m_credentials.token)});
    request.headers.push_back({"Accept", "application/vnd.github+json"});
    request.headers.push_back({"X-GitHub-Api-Version", kApiVersion});
    /* Do not set User-Agent: the host owns that header and rejects requests that override it. */
    if (request.connectTimeoutMs == 0) {
        request.connectTimeoutMs = kConnectTimeoutMs;
    }
    if (request.idleTimeoutMs == 0) {
        request.idleTimeoutMs = kIdleTimeoutMs;
    }
    if (request.totalTimeoutMs == 0) {
        request.totalTimeoutMs = kTotalTimeoutMs;
    }

    /* Keep a copy so a request that cannot start still completes the chain instead of hanging. */
    auto on_failure = callback;
    m_pending = mods::http::request(request, std::move(callback));
    if (m_pending.handle() == 0 || m_pending.result() != MOD_OK) {
        const char* reason = "the HTTP service could not start the request";
        switch (m_pending.result()) {
        case MOD_UNAVAILABLE:
            reason = "network access is unavailable";
            break;
        case MOD_UNSUPPORTED:
            reason = "this Dusklight build does not allow HTTP requests from mods";
            break;
        case MOD_INVALID_ARGUMENT:
            reason = "the HTTP service rejected the request";
            break;
        case MOD_CONFLICT:
            reason = "too many requests are already running";
            break;
        default:
            break;
        }
        mods::http::Response failure;
        failure.error = HTTP_ERROR_NETWORK;
        failure.errorMessage = reason;
        on_failure(std::move(failure));
    }
}

void Client::fetch_file(std::string path, FileCallback callback, size_t max_body_bytes) {
    if (!m_credentials.complete()) {
        FileResult result;
        result.error = "the GitHub repository settings are incomplete";
        callback(std::move(result));
        return;
    }

    mods::http::Request request;
    request.method = HTTP_METHOD_GET;
    request.url = fmt::format("{}/repos/{}/{}/contents/{}?ref={}", kApiBase,
        encode_segment(m_credentials.owner), encode_segment(m_credentials.repo),
        encode_path(path), encode_segment(m_credentials.branch));
    request.maxBodyBytes = max_body_bytes;

    send(std::move(request),
        [this, callback = std::move(callback)](mods::http::Response response) mutable {
            handle_file_response(std::move(response), std::move(callback));
        });
}

void Client::fetch_head(HeadCallback callback) {
    if (!m_credentials.complete()) {
        HeadResult result;
        result.error = "the GitHub repository settings are incomplete";
        callback(std::move(result));
        return;
    }

    mods::http::Request request;
    request.method = HTTP_METHOD_GET;
    request.url = fmt::format("{}/repos/{}/{}/git/ref/heads/{}", kApiBase,
        encode_segment(m_credentials.owner), encode_segment(m_credentials.repo),
        encode_segment(m_credentials.branch));
    request.maxBodyBytes = 1024u * 1024u;

    send(std::move(request),
        [this, callback = std::move(callback)](mods::http::Response response) mutable {
            handle_head_response(std::move(response), std::move(callback));
        });
}

void Client::commit_file(std::string path, std::string_view headline,
    std::span<const uint8_t> contents, std::string expected_head_oid,
    CommitCallback callback) {
    if (!m_credentials.complete()) {
        CommitResult result;
        result.error = "the GitHub repository settings are incomplete";
        callback(std::move(result));
        return;
    }

    json::Value branch = json::Value::object();
    branch.set("repositoryNameWithOwner", json::Value{m_credentials.slug()});
    branch.set("branchName", json::Value{m_credentials.branch});

    json::Value message = json::Value::object();
    message.set("headline", json::Value{headline});

    json::Value addition = json::Value::object();
    addition.set("path", json::Value{std::move(path)});
    addition.set("contents", json::Value{base64_encode(contents)});

    json::Value additions = json::Value::array();
    additions.push(std::move(addition));

    json::Value file_changes = json::Value::object();
    file_changes.set("additions", std::move(additions));

    json::Value input = json::Value::object();
    input.set("branch", std::move(branch));
    input.set("message", std::move(message));
    input.set("fileChanges", std::move(file_changes));
    if (!expected_head_oid.empty()) {
        input.set("expectedHeadOid", json::Value{std::move(expected_head_oid)});
    }

    json::Value variables = json::Value::object();
    variables.set("input", std::move(input));

    json::Value root = json::Value::object();
    root.set("query", json::Value{kGraphqlQuery});
    root.set("variables", std::move(variables));

    mods::http::Request request;
    request.method = HTTP_METHOD_POST;
    request.url = fmt::format("{}/graphql", kApiBase);
    request.headers.push_back({"Content-Type", "application/json"});
    request.body = root.dump();
    request.maxBodyBytes = 1024u * 1024u;

    send(std::move(request),
        [this, callback = std::move(callback)](mods::http::Response response) mutable {
            handle_commit_response(std::move(response), std::move(callback));
        });
}

bool Client::busy() const {
    return static_cast<bool>(m_pending);
}

void Client::cancel() {
    m_pending.cancel();
    m_pending.detach();
}

void Client::handle_file_response(
    mods::http::Response response, FileCallback callback) {
    FileResult result;

    if (response.error != HTTP_ERROR_NONE) {
        result.error = transport_error(response, "fetching a file from GitHub");
        callback(std::move(result));
        return;
    }
    if (response.statusCode == 404) {
        result.ok = true;
        result.found = false;
        callback(std::move(result));
        return;
    }
    if (!response.ok()) {
        result.error = describe_http(response, "fetching a file from GitHub");
        callback(std::move(result));
        return;
    }

    json::Value root;
    std::string error;
    if (!json::Value::parse(body_text(response), root, &error) || !root.is_object()) {
        result.error = fmt::format("GitHub returned an unreadable file response: {}", error);
        callback(std::move(result));
        return;
    }

    if (const auto* type = root.find("type"); type != nullptr && type->is_string() &&
                                                 type->as_string() != "file") {
        result.error = fmt::format("'{}' is a {} in the repository, not a file",
            root.find("path") != nullptr ? root.find("path")->as_string() : std::string{"path"},
            type->as_string());
        callback(std::move(result));
        return;
    }

    if (const auto* encoding = root.find("encoding");
        encoding != nullptr && encoding->is_string() && encoding->as_string() == "none") {
        result.error = "the file is too large for the GitHub Contents API";
        callback(std::move(result));
        return;
    }

    const auto* content = root.find("content");
    if (content == nullptr || !content->is_string()) {
        result.error = "GitHub returned no file content";
        callback(std::move(result));
        return;
    }
    if (!base64_decode(content->as_string(), result.bytes)) {
        result.error = "GitHub returned invalid base64 file content";
        callback(std::move(result));
        return;
    }

    if (const auto* size = root.find("size"); size != nullptr && size->is_integer()) {
        result.size = static_cast<uint64_t>(size->as_int());
        if (result.size != result.bytes.size()) {
            result.error = fmt::format("GitHub returned {} bytes but announced {}",
                result.bytes.size(), result.size);
            result.bytes.clear();
            callback(std::move(result));
            return;
        }
    } else {
        result.size = result.bytes.size();
    }

    if (const auto* sha = root.find("sha"); sha != nullptr && sha->is_string()) {
        result.sha = sha->as_string();
    }

    result.ok = true;
    result.found = true;
    callback(std::move(result));
}

void Client::handle_head_response(mods::http::Response response, HeadCallback callback) {
    HeadResult result;

    if (response.error != HTTP_ERROR_NONE) {
        result.error = transport_error(response, "reading the branch");
        callback(std::move(result));
        return;
    }
    if (response.statusCode == 404) {
        result.error = fmt::format(
            "branch '{}' was not found; the repository needs at least one commit",
            m_credentials.branch);
        callback(std::move(result));
        return;
    }
    if (!response.ok()) {
        result.error = describe_http(response, "reading the branch");
        callback(std::move(result));
        return;
    }

    json::Value root;
    std::string error;
    if (!json::Value::parse(body_text(response), root, &error)) {
        result.error = fmt::format("GitHub returned an unreadable branch response: {}", error);
        callback(std::move(result));
        return;
    }

    const auto* object = root.find("object");
    const auto* sha = object != nullptr ? object->find("sha") : nullptr;
    if (sha == nullptr || !sha->is_string() || !is_commit_oid(sha->as_string())) {
        result.error = "GitHub returned no commit id for the branch";
        callback(std::move(result));
        return;
    }

    result.ok = true;
    result.oid = sha->as_string();
    callback(std::move(result));
}

void Client::handle_commit_response(
    mods::http::Response response, CommitCallback callback) {
    CommitResult result;

    if (response.error != HTTP_ERROR_NONE) {
        result.error = transport_error(response, "creating the commit");
        callback(std::move(result));
        return;
    }

    json::Value root;
    std::string error;
    const bool parsed =
        !response.body.empty() && json::Value::parse(body_text(response), root, &error);

    if (parsed) {
        if (const auto* errors = root.find("errors");
            errors != nullptr && errors->is_array() && !errors->items().empty()) {
            const std::string message = api_message(response);
            result.conflict = looks_like_conflict(message);
            result.error = result.conflict
                               ? fmt::format("the branch changed while syncing ({})", message)
                               : fmt::format("GitHub rejected the commit: {}",
                                     message.empty() ? "unknown error" : message);
            callback(std::move(result));
            return;
        }
    }

    if (!response.ok()) {
        result.conflict = response.statusCode == 409;
        result.error = describe_http(response, "creating the commit");
        callback(std::move(result));
        return;
    }

    if (!parsed) {
        result.error = fmt::format("GitHub returned an unreadable commit response: {}", error);
        callback(std::move(result));
        return;
    }

    const auto* data = root.find("data");
    const auto* mutation = data != nullptr ? data->find("createCommitOnBranch") : nullptr;
    const auto* commit = mutation != nullptr ? mutation->find("commit") : nullptr;
    const auto* oid = commit != nullptr ? commit->find("oid") : nullptr;
    if (oid == nullptr || !oid->is_string() || !is_commit_oid(oid->as_string())) {
        result.error = "GitHub did not return a commit id";
        callback(std::move(result));
        return;
    }

    result.ok = true;
    result.oid = oid->as_string();
    callback(std::move(result));
}

} // namespace cloud_sync::github
