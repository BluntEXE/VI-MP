// SPDX-License-Identifier: GPL-3.0-or-later
// core/stream_fetch.hpp against a fake server on loopback: what is taken, what is refused, the cache and its layout.
#include "stream_fetch.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>

#include <atomic>
#include <functional>
#include <map>
#include <mutex>

using namespace vimp_linux;
namespace fs = std::filesystem;

static int g_failed = 0;
static void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}

struct Fake {
    int listener = -1;
    std::string port;
    std::atomic<bool> stop{false};
    std::atomic<int> blobAsks{0};
    std::string lastPassword;
    using Reply = std::function<std::pair<int, std::string>(const std::string&)>;
    std::mutex mutex;
    Reply answer;
    void setAnswer(Reply f) { std::lock_guard<std::mutex> lock(mutex); answer = std::move(f); }
    std::string password() { std::lock_guard<std::mutex> lock(mutex); return lastPassword; }
    std::thread worker;
    Fake() {
        listener = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(listener, reinterpret_cast<sockaddr*>(&a), sizeof a);
        listen(listener, 8);
        socklen_t len = sizeof a;
        getsockname(listener, reinterpret_cast<sockaddr*>(&a), &len);
        port = std::to_string(ntohs(a.sin_port));
        timeval tv{0, 100000};
        setsockopt(listener, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        worker = std::thread([this] {
            while (!stop) {
                pollfd p{listener, POLLIN, 0};
                if (poll(&p, 1, 50) <= 0) continue;
                const int c = accept(listener, nullptr, nullptr);
                char buf[2048];
                const ssize_t n = recv(c, buf, sizeof buf, 0);
                const std::string req(buf, n > 0 ? static_cast<size_t>(n) : 0);
                const size_t sp = req.find(' '), sp2 = req.find(' ', sp + 1);
                const std::string path = req.substr(sp + 1, sp2 - sp - 1);
                const size_t pw = req.find("X-VIMP-Password: ");
                Reply responder;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    responder = answer;
                    lastPassword = pw == std::string::npos ? "" : req.substr(pw + 17, req.find("\r\n", pw) - pw - 17);
                }
                if (path.rfind("/vimp/stream/", 0) == 0) ++blobAsks;
                const auto a2 = responder(path);
                const std::string head = "HTTP/1.0 " + std::to_string(a2.first) + " X\r\nContent-Length: " + std::to_string(a2.second.size()) + "\r\n\r\n";
                send(c, head.data(), head.size(), MSG_NOSIGNAL);
                send(c, a2.second.data(), a2.second.size(), MSG_NOSIGNAL);
                close(c);
            }
        });
    }
    ~Fake() {
        stop = true;
        worker.join();
        close(listener);
    }
};

static std::string listOf(const std::vector<std::pair<std::string, std::string>>& files, const std::string& rev) {
    std::string j = "{\"revision\":\"" + rev + "\",\"files\":[";
    for (size_t i = 0; i < files.size(); ++i) {
        j += std::string(i ? "," : "") + "{\"resource\":\"r\",\"path\":\"" + files[i].first + "\",\"sha256\":\"" +
             filecache::hex(filecache::sha256(files[i].second)) + "\",\"size\":" + std::to_string(files[i].second.size()) + "}";
    }
    return j + "]}";
}

static fs::path tmp(const char* n) {
    const fs::path p = fs::temp_directory_path() / (std::string("vimp-sf-") + n + "-" + std::to_string(getpid()));
    fs::remove_all(p);
    return p;
}

// One close-after-response loopback server; independent of the persistent cache fixtures.
static sf::Answer getLocal(const std::vector<std::string>& chunks, uint64_t limit, int deadline = 2000, int gap = 0) {
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t n = sizeof addr;
    if (fd < 0 || bind(fd, reinterpret_cast<sockaddr*>(&addr), n) != 0 || listen(fd, 1) != 0 ||
        getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &n) != 0) {
        std::perror("loopback fixture");
        std::exit(2);
    }
    std::thread writer([&] {
        const int peer = accept(fd, nullptr, nullptr);
        char request[512];
        if (peer >= 0 && recv(peer, request, sizeof request, 0) > 0) {
            for (size_t i = 0; i < chunks.size(); ++i) {
                if (i && gap) std::this_thread::sleep_for(std::chrono::milliseconds(gap));
                const auto& data = chunks[i];
                size_t at = 0;
                while (at < data.size()) {
                    const auto n = send(peer, data.data()+at, data.size()-at, MSG_NOSIGNAL);
                    if (n <= 0) break;
                    at += static_cast<size_t>(n);
                }
                if (at != data.size()) break;
            }
        }
        if (peer >= 0) close(peer);
    });
    const auto result = sf::httpGet("127.0.0.1", std::to_string(ntohs(addr.sin_port)), "/plain", "", limit, deadline);
    writer.join();
    close(fd);
    return result;
}

int main() {
    {
        check(getLocal({"HTTP/1.0 200 OK\r\nContent-Length: 3\r\n\r", "\nabc"}, 3).body == "abc",
              "split delimiter, body exactly at its cap");
        check(getLocal({"HTTP/1.0 200 OK\r\n\r\nabc"}, 2).status == 0, "close-delimited body obeys its cap");
        check(getLocal({"HTTP/1.0 200 OK\r\nContent-Length: 3\r\n\r\na"}, 3).status == 0, "short body fails");
        check(getLocal({"HTTP/1.0 200 OK\r\nX-Label: " + std::string(sf::kMaxHeader, 'a') + "\r\n\r\n"}, 32).status == 0,
              "header budget independent of body budget");
        check(getLocal({"HTTP/1.0 200 OK\r\nContent-Length: 4\r\n\r\n", "1", "2", "3", "4"}, 4, 120, 50).status == 0,
              "partial progress does not renew the absolute I/O deadline");
    }
    const std::string rev(64, 'a');
    const std::string zdr = std::string(5000, 'z') + "bench", ztyp = "typ";
    {
        // Metadata controls are checked both after JSON decoding and by the filesystem allowlist.
        sf::Json j;
        check(sf::JsonReader(R"("Bench\u002ezdr")").parse(&j) && j.str == "Bench.zdr", "ASCII JSON escape is decoded");
        check(!sf::pathAllowed(std::string("a\0b.zdr", 7)), "embedded NUL is not a filename character");
        check(!sf::JsonReader(R"("x\q")").parse(&j) && !sf::JsonReader(R"("x\u12xz")").parse(&j) &&
              !sf::JsonReader("\"line\nbreak\"").parse(&j), "invalid escapes and raw controls are not JSON");
        check(!sf::JsonReader("01").parse(&j) && !sf::JsonReader("1.").parse(&j), "invalid numeric tokens are not JSON");
        filecache::Hash parsed{};
        std::vector<sf::Listed> listed;
        std::string why;
        const std::string entry = listOf({{"x.zdr", "ab"}}, rev);
        auto badsize = entry;
        badsize.replace(badsize.find("\"size\":2"), 8, "\"size\":2.5");
        check(!sf::parseList(badsize, &parsed, &listed, &why), "a size is an exact byte count");
        const std::string badpath = listOf({{"x\\u0000.zdr","x"}}, rev);
        check(!sf::parseList(badpath, &parsed, &listed, &why), "escaped NUL remains invalid after decoding");
        check(sf::place("props/Addon/Bench.zdr") == fs::path("addon") / "bench.zdr" &&
              sf::place("addon/props/Bench.zdr") == "bench.zdr", "only immediate addon parent changes asset layout");
        const auto base = tmp("quota");
        fs::create_directories(base / "old");
        std::ofstream(base/"old"/"asset") << "data";
        check(sf::roomFor(base, 2, 1, 6, 3) && !sf::roomFor(base, 3, 1, 6, 3) &&
              !sf::roomFor(base, 2, 2, 6, 3) && fs::exists(base/"old"/"asset"),
              "byte/entry quotas include old revisions without removing them");
        fs::create_directory(base / ".revision");
        check(!sf::writeRevision(base, parsed), "unwritable revision marker is a failed commit");
        sf::CacheWriter first, second;
        check(first.acquire(base) && !second.acquire(base), "concurrent writer refused without mutating active layout");
    }
    const auto files = std::vector<std::pair<std::string, std::string>>{{"props/Bench.zdr", zdr}, {"props/Addon/bench.ztyp", ztyp}};
    auto serve = [&](const std::string& list) {
        return [=](const std::string& path) -> std::pair<int, std::string> {
            if (path == "/vimp/stream.json") return {200, list};
            for (const auto& f : files)
                if (path == "/vimp/stream/" + filecache::hex(filecache::sha256(f.second))) return {200, f.second};
            return {404, ""};
        };
    };
    {
        Fake s;
        s.setAnswer(serve(listOf(files, rev)));
        const fs::path base = tmp("a");
        const std::string line = sf::fetch("127.0.0.1", s.port, "127.0.0.1:7788", "pw", base);
        check(line.rfind("ready\t", 0) == 0 && line.find(rev) != std::string::npos, "a list and its files: ready, with the revision");
        const fs::path dir = line.substr(6, line.find('\t', 6) - 6);
        std::string got;
        check(sf::readAll(dir / "bench.zdr", &got) && got == zdr, "a file is laid out flat under its lower case name");
        check(sf::readAll(dir / ".revision", &got) && got == rev, ".revision is there");
        check(s.password() == "pw", "the password goes in X-VIMP-Password");
        check(sf::readAll(dir / "addon"/"bench.ztyp", &got) && got == ztyp, "addon path is present in a published revision");
        const int asked = s.blobAsks;
        check(sf::fetch("127.0.0.1", s.port, "127.0.0.1:7788", "pw", base) == line && s.blobAsks == asked, "the second time nothing is downloaded");
        fs::rename(dir / "addon"/"bench.ztyp",dir / "bench.ztyp");
        check(sf::fetch("127.0.0.1", s.port, "127.0.0.1:7788", "pw", base) == line &&
              !fs::exists(dir / "bench.ztyp") && fs::exists(dir/"addon"/"bench.ztyp") && s.blobAsks == asked,
              "legacy flat layout is atomically repaired from existing blobs");
        // A stale same-size file is not proof of valid cached content.
        fs::remove(dir / "bench.zdr");
        std::ofstream(dir / "bench.zdr", std::ios::binary) << std::string(zdr.size(), 'q');
        check(sf::fetch("127.0.0.1", s.port, "127.0.0.1:7788", "pw", base) == line &&
              sf::readAll(dir / "bench.zdr", &got) && got == zdr && s.blobAsks == asked,
              "same-size stale asset repaired from the verified blob");
        fs::remove_all(dir);
        check(sf::fetch("127.0.0.1", s.port, "127.0.0.1:7788", "pw", base) == line && s.blobAsks == asked, "a lost folder is laid out again from the blobs");
    }
    {
        Fake s;
        s.setAnswer([&](const std::string& p) -> std::pair<int, std::string> {
            if (p == "/vimp/stream.json") return {200, listOf(files, rev)};
            return {200, "evil"};
        });
        const std::string line = sf::fetch("127.0.0.1", s.port, "x", "", tmp("b"));
        check(line.rfind("error\t", 0) == 0 && line.find("other bytes") != std::string::npos, "wrong bytes stop it (the hash is checked)");
        check(s.blobAsks == 4, "and it tries 4 times");
    }
    {
        Fake s;
        s.setAnswer([](const std::string&) -> std::pair<int, std::string> { return {404, ""}; });
        check(sf::fetch("127.0.0.1", s.port, "x", "", tmp("c")) == "none", "404: the server streams nothing");
        s.setAnswer([](const std::string&) -> std::pair<int, std::string> { return {401, ""}; });
        check(sf::fetch("127.0.0.1", s.port, "x", "", tmp("c")).find("password") != std::string::npos, "401: the password is not right");
        s.setAnswer([&](const std::string&) -> std::pair<int, std::string> { return {200, listOf({{"../evil.zdr", "x"}}, rev)}; });
        check(sf::fetch("127.0.0.1", s.port, "x", "", tmp("c")).find("does not take") != std::string::npos, "a path with .. is refused");
        s.setAnswer([&](const std::string&) -> std::pair<int, std::string> { return {200, listOf({{"a/x.zdr", "1"}, {"b/X.zdr", "2"}}, rev)}; });
        check(sf::fetch("127.0.0.1", s.port, "x", "", tmp("c")).find("two files named") != std::string::npos, "two files with one name are refused");
        s.setAnswer([&](const std::string&) -> std::pair<int, std::string> { return {200, "not json"}; });
        check(sf::fetch("127.0.0.1", s.port, "x", "", tmp("c")).find("not readable") != std::string::npos, "a list that is not JSON is refused");
    }
    check(sf::pathAllowed("props/plaza_bench-01.ZTYP") && sf::pathAllowed("anim@heists.zcd") && !sf::pathAllowed("nul.zdr") &&
              !sf::pathAllowed("aux/bench.zdr") && !sf::pathAllowed("bench.exe") && !sf::pathAllowed("a//b.zdr") && !sf::pathAllowed("a/.zdr"),
          "the path rules match proto/src/streamfile.rs");
    check(sf::serverKey(" 127.0.0.1:7788 ") == sf::serverKey("127.0.0.1:7788") && sf::serverKey("A") == sf::serverKey("a"), "the server key ignores case and spaces");
    check(sf::fetch("127.0.0.1", "1", "x", "", tmp("d")).find("did not answer") != std::string::npos, "no server: it says so");
    std::printf("%s\n", g_failed ? "FAILED" : "all ok");
    return g_failed ? 1 : 0;
}
