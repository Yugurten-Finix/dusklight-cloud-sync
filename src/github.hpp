#pragma once

#include "mods/svc/http.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cloud_sync::github {

struct Credentials {
    std::string owner;
    std::string repo;
    std::string branch;
    std::string token;

    bool complete() const;
    std::string slug() const;
};

struct FileResult {
    bool ok = false;
    bool found = false; /* false for a 404, which callers treat as "not created yet" */
    std::vector<uint8_t> bytes;
    std::string sha; /* GitHub blob id, informational only */
    uint64_t size = 0;
    std::string error;
};

struct HeadResult {
    bool ok = false;
    std::string oid;
    std::string error;
};

struct CommitResult {
    bool ok = false;
    bool conflict = false; /* the branch moved while the commit was being built */
    std::string oid;
    std::string error;
};

using FileCallback = std::function<void(FileResult)>;
using HeadCallback = std::function<void(HeadResult)>;
using CommitCallback = std::function<void(CommitResult)>;

/*
 * Asynchronous GitHub client: reads use the Contents and Git REST APIs, writes use the GraphQL
 * createCommitOnBranch mutation (the only write path the HTTP service can reach).
 *
 * Only one request may be in flight per client; every call replaces the previous Pending.
 * Callbacks run on the game thread from HttpService.
 */
class Client {
public:
    void reset(Credentials credentials);
    const Credentials& credentials() const { return m_credentials; }

    void fetch_file(std::string path, FileCallback callback, size_t max_body_bytes = 16u * 1024u * 1024u);
    void fetch_head(HeadCallback callback);
    void commit_file(std::string path, std::string_view headline,
        std::span<const uint8_t> contents, std::string expected_head_oid, CommitCallback callback);

    bool busy() const;
    void cancel();

private:
    void send(mods::http::Request request, std::function<void(mods::http::Response)> callback);
    void handle_file_response(mods::http::Response response, FileCallback callback);
    void handle_head_response(mods::http::Response response, HeadCallback callback);
    void handle_commit_response(mods::http::Response response, CommitCallback callback);

    Credentials m_credentials;
    mods::http::Pending m_pending;
};

/* Percent-encodes one path segment (keeps slashes out of the value). */
std::string encode_segment(std::string_view value);

/* Percent-encodes each '/'-separated segment but keeps the separators. */
std::string encode_path(std::string_view path);

} // namespace cloud_sync::github
