// SPDX-License-Identifier: GPL-3.0-or-later
// `vimp-linux-helper --stream-fetch`: what cli/src/streamcache.rs (`vimp stream-fetch`, the launcher's download of a
// server's streamed files) does, for the Linux client, whose game has no network. Same HTTP calls (the list at
// /vimp/stream.json, each file at /vimp/stream/<sha256>), the same rules for what is taken, the same cache layout:
//   <base>/blobs/<two hex>/<sha256>          each file once, by its hash
//   <base>/servers/<key>/<rev12>/<name>      one folder per revision, files flat under the names the game knows
//   <base>/servers/<key>/<rev12>/.revision   written last: a folder without it is half made
// The answer is one line, as the launcher prints it: `ready<TAB>folder<TAB>revision`, `none`, or `error<TAB>why`.
// Admission limits apply across revisions. Do not delete previously published paths underneath running games.
#pragma once

#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>

#include "http_transport.hpp"
#include <algorithm>
#include <charconv>
#include <string_view>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <map>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/syscall.h>
#include <linux/fs.h>
#include <string>
#include <thread>
#include <vector>

#include "filecache.h"

namespace vimp_linux {
namespace sf {

constexpr uint64_t kMaxFile = 512ull << 20, kMaxTotal = 8ull << 30;
constexpr size_t kMaxFiles = 8192, kMaxPath = 160, kMaxName = 96, kMaxFullPath = 240;
constexpr int kTries = 4;

// A short fixed response keeps a short deadline. Scale the total budget for valid large assets
// rather than imposing the same 15 s (over 34 MiB/s for a 512 MiB file) on every connection.
inline int blobTimeoutMs(uint64_t size) {
    return 15000 + static_cast<int>(std::min<uint64_t>(285000, std::min(size, kMaxFile) * 1000 / (512 * 1024)));
}

inline const std::set<std::string>& extensions() {
    static const std::set<std::string> e = {
        "zdr", "zft", "zdd", "ztd", "zbn", "zbdr", "zbdd", "zbft", "zvert", "zcd", "zfid", "ztsl",
        "ztyp", "zmap", "znv", "zcov", "zsp", "zsm", "zhdat", "zmsk", "zpt", "zkit", "zcg", "zcgc", "zcps",
        "zmt", "zdatb", "zldbmt", "zfc", "zlfc",
        "zad", "zas", "zasd", "zascd", "zpm", "zpmd", "zmmd", "zrd", "zjd", "zfd", "zsmam", "mrf", "gfx"};
    return e;
}

inline std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

inline bool deviceName(const std::string& part) {
    const std::string stem = lower(part.substr(0, part.find('.')));
    return stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" ||
           (stem.size() == 4 && (stem.rfind("com", 0) == 0 || stem.rfind("lpt", 0) == 0) && std::isdigit(static_cast<unsigned char>(stem[3])));
}

inline bool okPart(const std::string& s) {
    if (s.empty() || deviceName(s) || s == "." || s == ".." || s.back() == '.') return false;
    for (unsigned char c : s)
        if (!(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9') &&
            std::string_view("_-.+@^~").find(static_cast<char>(c)) == std::string_view::npos) return false;
    return true;
}

// proto/src/streamfile.rs path_allowed
inline bool pathAllowed(const std::string& path) {
    if (path.empty() || path.size() > kMaxPath) return false;
    size_t at = 0;
    for (;;) {
        const size_t s = path.find('/', at);
        if (!okPart(path.substr(at, s == std::string::npos ? std::string::npos : s - at))) return false;
        if (s == std::string::npos) break;
        at = s + 1;
    }
    const std::string name = path.substr(path.rfind('/') == std::string::npos ? 0 : path.rfind('/') + 1);
    if (name.size() > kMaxName) return false;
    const size_t dot = name.rfind('.');
    return dot != std::string::npos && dot > 0 && extensions().count(lower(name.substr(dot + 1)));
}

inline std::string assetName(const std::string& path) {
    return lower(path.substr(path.rfind('/') == std::string::npos ? 0 : path.rfind('/') + 1));
}

// ---- a small JSON reader: enough for /vimp/stream.json ----
struct Json {
    enum Kind { Null, Bool, Num, Str, Arr, Obj } kind = Null;
    std::string str;
    std::vector<Json> arr;
    std::vector<std::pair<std::string, Json>> obj;
    const Json* get(const std::string& k) const {
        for (const auto& p : obj)
            if (p.first == k) return &p.second;
        return nullptr;
    }
};

class JsonReader {
public:
    explicit JsonReader(const std::string& t) : t_(t) {}
    bool parse(Json* out) {
        ws();
        if (!value(out, 0)) return false;
        ws();
        return i_ == t_.size();
    }

private:
    const std::string& t_;
    size_t i_ = 0, nodes_ = 0;
    void ws() {
        while (i_ < t_.size() && (t_[i_] == ' ' || t_[i_] == '\t' || t_[i_] == '\r' || t_[i_] == '\n')) ++i_;
    }
    bool lit(const char* w) {
        const size_t n = std::strlen(w);
        if (t_.compare(i_, n, w) != 0) return false;
        i_ += n;
        return true;
    }
    bool hex4(unsigned& code) {
        if (t_.size() - i_ < 4) return false;
        code = 0;
        for (int n = 0; n < 4; ++n) {
            const char c = t_[i_++];
            if (c >= '0' && c <= '9') code = code * 16 + c - '0';
            else if (c >= 'a' && c <= 'f') code = code * 16 + c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') code = code * 16 + c - 'A' + 10;
            else return false;
        }
        return true;
    }
    // Return UTF-8 for JSON's \uXXXX escapes. Unpaired surrogate halves are not scalar values.
    static void utf8(unsigned u, std::string& out) {
        if (u < 128) out.push_back(static_cast<char>(u));
        else {
            if (u >= 65536) {
                out.push_back(static_cast<char>(0xf0 | (u >> 18)));
                out.push_back(static_cast<char>(0x80 | ((u >> 12) & 63)));
            } else if (u >= 2048) out.push_back(static_cast<char>(0xe0 | (u >> 12)));
            else out.push_back(static_cast<char>(0xc0 | (u >> 6)));
            if (u >= 2048) out.push_back(static_cast<char>(0x80 | ((u >> 6) & 63)));
            out.push_back(static_cast<char>(0x80 | (u & 63)));
        }
    }
    bool string(std::string* s) {
        if (i_ >= t_.size() || t_[i_++] != '"') return false;
        while (i_ < t_.size()) {
            unsigned char c = t_[i_++];
            if (c == '"') return true;
            if (c < 32) return false;
            if (c >= 128) {
                const int n = c >= 0xc2 && c <= 0xdf ? 1 : c >= 0xe0 && c <= 0xef ? 2 : c >= 0xf0 && c <= 0xf4 ? 3 : 0;
                if (!n || t_.size() - i_ < static_cast<size_t>(n)) return false;
                unsigned u = c & (127u >> (n + 1));
                for (int j = 0; j < n; ++j) {
                    unsigned char tail = t_[i_++];
                    if ((tail & 0xc0) != 0x80) return false;
                    u = (u << 6) | (tail & 63);
                }
                if ((n == 2 && u < 2048) || (n == 3 && u < 65536) || (u >= 0xd800 && u <= 0xdfff) || u > 0x10ffff) return false;
                utf8(u, *s);
                continue;
            }
            if (c != '\\') { s->push_back(static_cast<char>(c)); continue; }
            if (i_ == t_.size()) return false;
            switch (char e = t_[i_++]) {
                case '"': case '\\': case '/': s->push_back(e); break;
                case 'n': s->push_back('\n'); break;
                case 't': s->push_back('\t'); break;
                case 'r': s->push_back('\r'); break;
                case 'b': s->push_back('\b'); break;
                case 'f': s->push_back('\f'); break;
                case 'u': {
                    unsigned u;
                    if (!hex4(u)) return false;
                    if (u >= 0xd800 && u <= 0xdbff) {
                        unsigned low;
                        if (!lit("\\u") || !hex4(low) || low < 0xdc00 || low > 0xdfff) return false;
                        u = 0x10000 + ((u - 0xd800) << 10) + (low - 0xdc00);
                    } else if (u >= 0xdc00 && u <= 0xdfff) return false;
                    utf8(u, *s);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }
    bool digits() {
        const size_t at = i_;
        while (i_ < t_.size() && t_[i_] >= '0' && t_[i_] <= '9') ++i_;
        return at != i_;
    }
    bool number(Json* o) {
        const size_t start = i_;
        lit("-");
        if (!lit("0") && !digits()) return false;
        if (lit(".") && !digits()) return false;
        if (lit("e") || lit("E")) {
            if (!lit("+")) lit("-");
            if (!digits()) return false;
        }
        o->kind = Json::Num;
        o->str = t_.substr(start, i_ - start);
        return true;
    }
    bool value(Json* o, int depth) {
        if (++nodes_ > kMaxFiles * 10 + 64 || depth > 16 || i_ >= t_.size()) return false;
        const char c = t_[i_];
        if (c == '{') {
            std::set<std::string> keys;
            o->kind = Json::Obj;
            ++i_;
            ws();
            if (i_ < t_.size() && t_[i_] == '}') return ++i_, true;
            for (;;) {
                ws();
                std::string k;
                if (!string(&k) || !keys.insert(k).second) return false;
                ws();
                if (i_ >= t_.size() || t_[i_++] != ':') return false;
                ws();
                Json v;
                if (!value(&v, depth + 1)) return false;
                o->obj.emplace_back(std::move(k), std::move(v));
                ws();
                if (i_ < t_.size() && t_[i_] == ',') { ++i_; continue; }
                if (i_ < t_.size() && t_[i_] == '}') return ++i_, true;
                return false;
            }
        }
        if (c == '[') {
            o->kind = Json::Arr;
            ++i_;
            ws();
            if (i_ < t_.size() && t_[i_] == ']') return ++i_, true;
            for (;;) {
                ws();
                Json v;
                if (!value(&v, depth + 1)) return false;
                o->arr.push_back(std::move(v));
                ws();
                if (i_ < t_.size() && t_[i_] == ',') { ++i_; continue; }
                if (i_ < t_.size() && t_[i_] == ']') return ++i_, true;
                return false;
            }
        }
        if (c == '"') { o->kind = Json::Str; return string(&o->str); }
        if (lit("true") || lit("false")) { o->kind = Json::Bool; return true; }
        if (lit("null")) return true;
        return number(o);
    }
};

// ---- HTTP: status and body of one GET, the body up to `max` ----
struct Answer {
    int status = 0;
    std::string body, error;
};

// A resource response has one final HTTP/1.x status and either a fixed-size or close-delimited
// body. Do not accumulate an unbounded header, decode ambiguous framing or count a timeout as EOF.
constexpr size_t kMaxHeader = 32 * 1024;
inline bool responseHead(const std::string& head, int& status, bool& hasLength, uint64_t& length) {
    const size_t eol = head.find("\r\n");
    if (eol == std::string::npos || eol < 12 ||
        (head.compare(0, 9, "HTTP/1.0 ") && head.compare(0, 9, "HTTP/1.1 ")) ||
        (eol > 12 && head[12] != ' ')) return false;
    const auto st = std::from_chars(head.data() + 9, head.data() + 12, status);
    if (st.ec != std::errc{} || st.ptr != head.data() + 12 || status < 200 || status > 599) return false;
    for (size_t at = eol + 2; at < head.size();) {
        const size_t end = head.find("\r\n", at);
        if (end == std::string::npos) return false;
        if (end == at) return end + 2 == head.size();
        size_t colon = head.find(':', at);
        if (colon == std::string::npos || colon >= end || colon == at) return false;
        for (size_t i = at; i < end; ++i) {
            const unsigned char c = head[i];
            if (c < 32 && !(i > colon && c == '\t')) return false;
            if (c == 127 || (i < colon && c == ' ')) return false;
        }
        const auto key = lower(head.substr(at, colon - at));
        if (key == "transfer-encoding") return false; // not part of our HTTP/1.0 contract
        if (key == "content-length") {
            if (hasLength) return false;
            size_t first = colon + 1, last = end;
            while (first < last && (head[first] == ' ' || head[first] == '\t')) ++first;
            while (last > first && (head[last-1] == ' ' || head[last-1] == '\t')) --last;
            const auto n = std::from_chars(head.data() + first, head.data() + last, length);
            if (n.ec != std::errc{} || n.ptr != head.data() + last) return false;
            hasLength = true;
        }
        at = end + 2;
    }
    return false;
}
inline Answer httpGet(const std::string& host, const std::string& port, const std::string& path, const std::string& password,
                      uint64_t max, int timeoutMs = 15000) {
    if (!http_transport::validTarget(path)) return {0, {}, "invalid request path"};
    http_transport::Connection conn(timeoutMs);
    if (!conn.open(host, port)) return {0, {}, "cannot connect to " + host + ":" + port};
    std::string req = "GET " + path + " HTTP/1.0\r\nHost: vimp\r\nConnection: close\r\n";
    if (std::any_of(password.begin(), password.end(), [](unsigned char c) { return c < 32 || c == 127; }))
        return {0, {}, "invalid password header"};
    if (!password.empty()) req += "X-VIMP-Password: " + password + "\r\n";
    if (!conn.writeAll(req + "\r\n")) return {0, {}, "cannot send the request"};
    Answer a;
    std::string head;
    bool hasLength = false;
    uint64_t length = 0;
    char buf[16384];
    for (;;) {
        const auto n = conn.readSome(buf, sizeof buf);
        if (n < 0) return {0, {}, "HTTP read failed or timed out"};
        if (!n) {
            if (!a.status || (hasLength && a.body.size() != length)) return {0, {}, "the answer ended early"};
            return a;
        }
        size_t count = static_cast<size_t>(n);
        const char* start = buf;
        if (!a.status) {
            const auto old = head.size();
            // At most one extra fixed-size transport chunk is examined.
            head.append(buf, count);
            const size_t end = head.find("\r\n\r\n", old > 3 ? old - 3 : 0);
            if (end == std::string::npos) {
                if (head.size() >= kMaxHeader) return {0, {}, "HTTP headers too large"};
                continue;
            }
            if (end + 4 > kMaxHeader) return {0, {}, "HTTP headers too large"};
            count = head.size() - (end + 4);
            start = buf + n - count;
            head.resize(end + 4);
            if (!responseHead(head, a.status, hasLength, length)) return {0, {}, "invalid HTTP response headers"};
            if (hasLength && length > max) return {0, {}, "declared body too large"};
        }
        const uint64_t cap = hasLength ? length : max;
        if (count > cap - a.body.size()) return {0, {}, "HTTP body too large"};
        a.body.append(start, count);
        if (hasLength && a.body.size() == length) return a;
    }
}

// ---- the fetch ----
struct Listed {
    std::string resource, path;
    filecache::Hash sha{};
    uint64_t size = 0;
};

inline bool fromHex(const std::string& h, filecache::Hash* out) {
    if (h.size() != 64) return false;
    auto nib = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    for (size_t i = 0; i < 32; ++i) {
        const int a = nib(h[2 * i]), b = nib(h[2 * i + 1]);
        if (a < 0 || b < 0) return false;
        (*out)[i] = static_cast<uint8_t>(a * 16 + b);
    }
    return true;
}

// false: why (cli/src/streamcache.rs parse_list)
inline bool parseList(const std::string& body, filecache::Hash* revision, std::vector<Listed>* files, std::string* why) {
    Json j;
    if (!JsonReader(body).parse(&j) || j.kind != Json::Obj) return *why = "the streamed file list is not readable", false;
    const Json* rev = j.get("revision");
    if (!rev || rev->kind != Json::Str || !fromHex(rev->str, revision)) return *why = "the streamed file list has no revision", false;
    const Json* arr = j.get("files");
    if (!arr || arr->kind != Json::Arr) return *why = "the streamed file list has no files", false;
    if (arr->arr.size() > kMaxFiles) return *why = "it streams more than " + std::to_string(kMaxFiles) + " files", false;
    std::set<std::string> names;
    std::map<filecache::Hash, uint64_t> sizes;
    for (const Json& f : arr->arr) {
        const Json *res = f.get("resource"), *path = f.get("path"), *sha = f.get("sha256"), *size = f.get("size");
        Listed l;
        if (f.kind != Json::Obj || !res || res->kind != Json::Str || !path || path->kind != Json::Str || !sha || sha->kind != Json::Str ||
            !fromHex(sha->str, &l.sha) || !size || size->kind != Json::Num)
            return *why = "an entry of the streamed file list is not readable", false;
        if (res->str.empty() || res->str.size() > kMaxPath ||
            std::any_of(res->str.begin(), res->str.end(), [](unsigned char c) { return c < 32 || c == 127; }))
            return *why = "invalid resource name", false;
        std::string shown;
        for (unsigned char c : path->str.substr(0, 80))
            if (c >= 0x20 && c != 0x7f) shown.push_back(static_cast<char>(c));
        if (!pathAllowed(path->str))
            return *why = "it streams a file this version of VI:MP does not take (" + shown + "): update VI:MP, or tell the server's owner", false;
        const auto parsed = std::from_chars(size->str.data(), size->str.data() + size->str.size(), l.size);
        if (parsed.ec != std::errc{} || parsed.ptr != size->str.data() + size->str.size() || l.size == 0 || l.size > kMaxFile)
            return *why = "it streams a file of a size VI:MP does not take (" + shown + ")", false;
        if (!names.insert(assetName(path->str)).second) return *why = "it streams two files named " + assetName(path->str), false;
        const auto known = sizes.emplace(l.sha, l.size);
        if (!known.second && known.first->second != l.size) return *why = "conflicting sizes for one blob", false;
        l.resource = res->str;
        l.path = path->str;
        files->push_back(std::move(l));
    }
    return true;
}

namespace fs = std::filesystem;

inline fs::path place(const std::string& path) {
    const fs::path p(path);
    const auto name = assetName(path);
    return lower(p.parent_path().filename().string()) == "addon" ? fs::path("addon") / name : fs::path(name);
}

// One cooperating writer; no cross-revision pruning or eviction of files still used by a game.
struct CacheWriter {
    int fd = -1;
    bool acquire(const fs::path& base) {
        std::error_code ec;
        fs::create_directories(base, ec);
        if (ec) return false;
        fd = ::open((base / ".stream-fetch.lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
        return fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0;
    }
    ~CacheWriter() { if (fd >= 0) ::close(fd); }
};

inline bool roomFor(const fs::path& base, uint64_t addedBytes, size_t addedEntries,
                    uint64_t capBytes = 2 * kMaxTotal + (1ull << 20), size_t capEntries = kMaxFiles * 32) {
    // Charge logical bytes (including both the blob and its layout) even on filesystems that hardlink them.
    // This also bounds copy fallback and retired layouts without needing an OS-specific active-game lease.
    if (addedBytes > capBytes || addedEntries > capEntries) return false;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec)) {
        if (++addedEntries > capEntries) return false;
        const auto type = it->symlink_status(ec);
        if (ec || (!fs::is_regular_file(type) && !fs::is_directory(type))) return false;
        if (fs::is_regular_file(type)) {
            const auto n = it->file_size(ec);
            if (ec || n > capBytes - addedBytes) return false;
            addedBytes += n;
        }
    }
    return !ec;
}

inline fs::path blobPath(const fs::path& base, const filecache::Hash& h) {
    const std::string x = filecache::hex(h);
    return base / "blobs" / x.substr(0, 2) / x;
}

inline bool readAll(const fs::path& p, std::string* out, uint64_t cap = kMaxFile) {
    std::error_code ec;
    if (!fs::is_regular_file(fs::symlink_status(p, ec))) return false;
    const auto n = fs::file_size(p, ec);
    if (ec || n > cap) return false;
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out->resize(static_cast<size_t>(n));
    return static_cast<bool>(f.read(out->data(), static_cast<std::streamsize>(n))) && f.peek() == std::ifstream::traits_type::eof() && !f.bad();
}

inline bool haveBlob(const fs::path& base, const Listed& l) {
    const fs::path p = blobPath(base, l.sha);
    std::error_code ec;
    const auto size = fs::file_size(p, ec);
    if (ec) return false;
    std::string b;
    if (size == l.size && readAll(p, &b, l.size) && filecache::sha256(b) == l.sha) return true;
    fs::remove(p, ec);
    return false;
}

inline bool putBlob(const fs::path& base, const Listed& l, const std::string& bytes) {
    const fs::path p = blobPath(base, l.sha);
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    const fs::path tmp = p.string() + ".part";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        f.close();
        if (!f) return false;
    }
    fs::rename(tmp, p, ec);
    return !ec;
}

inline bool laidOut(const fs::path& dir, const filecache::Hash& rev, const std::vector<Listed>& files, bool checkHash = true) {
    std::string r;
    if (!readAll(dir / ".revision", &r, 64) || r != filecache::hex(rev)) return false;
    for (const Listed& l : files) {
        std::error_code ec;
        const fs::path p = dir / place(l.path);
        if (!fs::is_regular_file(fs::symlink_status(p, ec)) || fs::file_size(p, ec) != l.size) return false;
        if (checkHash) {
            std::string bytes;
            if (!readAll(p, &bytes, l.size) || filecache::sha256(bytes) != l.sha) return false;
        }
    }
    return true;
}

inline bool writeRevision(const fs::path& dir, const filecache::Hash& rev) {
    std::ofstream marker(dir / ".revision", std::ios::binary | std::ios::trunc);
    marker << filecache::hex(rev);
    marker.close(); // includes flush errors
    return static_cast<bool>(marker);
}

inline std::string layOut(const fs::path& base, const fs::path& dir, const filecache::Hash& rev, const std::vector<Listed>& files) {
    std::error_code ec;
    if (laidOut(dir, rev, files)) return {};
    fs::create_directories(dir.parent_path(), ec);
    if (ec) return "cannot make the server cache: " + ec.message();
    std::string pattern = (dir.parent_path() / ".layout-XXXXXX").string();
    if (!::mkdtemp(pattern.data())) return "cannot stage the stream cache";
    struct Staged {
        fs::path p;
        ~Staged() { if (!p.empty()) { std::error_code err; fs::remove_all(p, err); } }
    } stage{pattern};
    for (const Listed& l : files) {
        const auto rel = place(l.path);
        const fs::path to = stage.p / rel;
        if ((dir / rel).string().size() > kMaxFullPath) return "the asset path is too long for the game";
        fs::create_directories(to.parent_path(), ec);
        if (ec) return "cannot create asset directory: " + ec.message();
        fs::create_hard_link(blobPath(base, l.sha), to, ec);
        if (ec) {
            ec.clear();
            fs::copy_file(blobPath(base, l.sha), to, fs::copy_options::none, ec);
            if (ec) return "cannot lay out " + rel.string() + ": " + ec.message();
        }
    }
    if (!writeRevision(stage.p, rev) || !laidOut(stage.p, rev, files, false)) return "cannot commit the stream revision";
    if (!fs::exists(dir, ec)) {
        fs::rename(stage.p, dir, ec);
        if (ec) return "cannot publish the stream revision: " + ec.message();
    } else {
        // Atomic repair of a legacy flat addon layout; keep displaced assets for any live user.
        if (ec || !fs::is_directory(fs::symlink_status(dir, ec))) return "the revision path is not a directory";
        std::string oldRev;
        if (readAll(dir / ".revision", &oldRev, 64) && oldRev != filecache::hex(rev)) return "conflicting revision directory";
        if (syscall(SYS_renameat2, AT_FDCWD, stage.p.c_str(), AT_FDCWD, dir.c_str(), RENAME_EXCHANGE) != 0)
            return "cannot atomically replace the stream revision";
    }
    stage.p.clear();
    return {};
}

inline std::string serverKey(const std::string& server) {
    std::string s = server;
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t lead = 0;
    while (lead < s.size() && std::isspace(static_cast<unsigned char>(s[lead]))) ++lead;
    return filecache::hex(filecache::sha256(lower(s.substr(lead)))).substr(0, 16);
}

// The launcher's answer line.
inline std::string fetch(const std::string& host, const std::string& port, const std::string& server, const std::string& password,
                         const fs::path& base) {
    const Answer list = httpGet(host, port, "/vimp/stream.json", password, 8u << 20);
    if (list.status == 0) return "error\tthe server did not answer (" + list.error + ")";
    if (list.status == 404) return "none";
    if (list.status == 401) return "error\tthe server's password is not right";
    if (list.status != 200) return "error\tthe streamed file list answered " + std::to_string(list.status);
    filecache::Hash rev{};
    std::vector<Listed> files;
    std::string why;
    if (!parseList(list.body, &rev, &files, &why)) return "error\t" + why;
    if (files.empty()) return "none";
    uint64_t all = 0;
    for (const Listed& l : files) all += l.size;
    if (all > kMaxTotal) return "error\tits streamed files are over " + std::to_string(kMaxTotal >> 30) + " GB";
    const fs::path dir = base / "servers" / serverKey(server) / filecache::hex(rev).substr(0, 12);
    CacheWriter writer;
    if (!writer.acquire(base)) return "error\tstream cache busy or unwritable";
    if (!laidOut(dir, rev, files)) {
        uint64_t added = all + 64; // layout and marker; count new blobs only once
        std::set<filecache::Hash> needed;
        for (const auto& f : files) {
            if (!needed.insert(f.sha).second) continue;
            std::error_code ec;
            if (fs::file_size(blobPath(base, f.sha), ec) != f.size || ec) added += f.size;
        }
        if (!roomFor(base, added, 4 * files.size() + 8))
            return "error\tstream cache full or unreadable; remove unused revisions while the game is closed";
        std::set<std::string> asked;
        for (const Listed& l : files) {
            if (!asked.insert(filecache::hex(l.sha)).second || haveBlob(base, l)) continue;
            const std::string name = l.resource + "/" + l.path;
            std::string last;
            bool got = false;
            for (int k = 0; k < kTries && !got; ++k) {
                if (k) std::this_thread::sleep_for(std::chrono::milliseconds(300 * k));
                const Answer a = httpGet(host, port, "/vimp/stream/" + filecache::hex(l.sha), password, l.size, blobTimeoutMs(l.size));
                if (a.status == 200 && a.body.size() == l.size && filecache::sha256(a.body) == l.sha) {
                    if (!putBlob(base, l, a.body)) return "error\tcannot write the stream cache (" + base.string() + ")";
                    got = true;
                } else {
                    last = a.status == 200 ? name + ": the server sent other bytes than it listed"
                           : a.status == 0 ? a.error
                                           : name + ": the server answered " + std::to_string(a.status);
                }
            }
            if (!got) return "error\t" + last;
        }
        const std::string e = layOut(base, dir, rev, files);
        if (!e.empty()) return "error\t" + e;
    }
    return "ready\t" + dir.string() + "\t" + filecache::hex(rev);
}

}  // namespace sf
}  // namespace vimp_linux
