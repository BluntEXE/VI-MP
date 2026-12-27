// SPDX-License-Identifier: GPL-3.0-or-later
// client/integrity.h on Linux: the report names the client's own files with their SHA-256, in the wire layout the
// server reads (proto/src/blob.rs), and a file that is not there is left out.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "integrity.h"

namespace {
int g_failed = 0;
void check(bool ok, const char *what) {
    std::printf("%s %s\n", ok ? "ok   " : "FAIL ", what);
    if (!ok) ++g_failed;
}
std::string hex(const filecache::Hash &h) {
    static const char d[] = "0123456789abcdef";
    std::string s;
    for (uint8_t b : h) {
        s.push_back(d[b >> 4]);
        s.push_back(d[b & 15]);
    }
    return s;
}
}  // namespace

int main() {
    char tmpl[] = "/tmp/integrity-linux-XXXXXX";
    const std::string dir = mkdtemp(tmpl);
    std::ofstream(dir + "/Libvimp_Mod.so") << "abc";
    std::ofstream(dir + "/mod.toml") << "";
    const std::string missing = dir + "/libvimp_js.so";

    const auto files = integrity::scanClientFiles({dir + "/mod.toml", dir + "/Libvimp_Mod.so", missing});
    check(files.size() == 2, "a file that is not there is left out");
    const integrity::File *mod = nullptr, *toml = nullptr;
    for (const auto &f : files) (f.name == "libvimp_mod.so" ? mod : toml) = &f;
    check(mod && toml, "the names are lower case, without the folder");
    check(mod && hex(mod->sha) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256 of 'abc'");
    check(toml && hex(toml->sha) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "SHA-256 of an empty file");
    check(mod && mod->place == integrity::kPlaceMods && mod->flags == 0, "an unrelated installed file is not the running module");
    check(toml && toml->flags == 0, "mod.toml is not a loaded file");

    const auto body = integrity::encode(files);
    check(body.size() == 3 + (1 + 1 + 32 + 1 + 8) + (1 + 1 + 32 + 1 + 14), "the report has the wire layout: header, then place, flags, hash, name length, name");
    check(body[0] == 1 && body[1] == 2 && body[2] == 0, "format 1, two files");

    std::ofstream(dir + "/mod.toml") << "changed";
    const auto again = integrity::scanClientFiles({dir + "/mod.toml"});
    check(again.size() == 1 && again[0].sha != toml->sha, "a changed file has another hash");

    for (const auto* helper : {"vimp-linux-helper", "vimp-linux-nui", "libvimp_js.so"}) {
        std::ofstream(dir + "/" + helper) << helper;
        const auto report = integrity::scanClientFiles({dir + "/" + helper});
        check(report.size() == 1 && report[0].flags == 0 && report[0].name == helper,
              "installed component is reported by basename without a process-load claim");
        std::remove((dir + "/" + helper).c_str());
    }
    std::remove((dir + "/Libvimp_Mod.so").c_str());
    if (symlink("/proc/self/exe", (dir + "/libvimp_mod.so").c_str()) == 0) {
        const auto self = integrity::scanClientFiles({dir + "/libvimp_mod.so"});
        check(self.size() == 1 && self[0].flags == integrity::kLoaded, "only the reporting object is marked loaded");
        std::remove((dir + "/libvimp_mod.so").c_str());
    } else {
        check(false, "could not construct running-object test fixture");
    }
    // Stops invalidate a pending report and the next server still receives its own first report.
    std::atomic<bool> alive{true};
    integrity::setClientFiles({dir + "/mod.toml"});
    for (int cycle = 0; cycle != 2; ++cycle) {
        integrity::start(nullptr, &alive);
        integrity::ask();
        integrity::stop();
        size_t count = 0;
        std::vector<uint8_t> out;
        check(!integrity::take(out, count), "disconnect drops stale reports");
        integrity::ask();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!integrity::take(out, count) && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        check(count == 1 && !out.empty(), "another request produces a fresh report");
        integrity::shutdown();
        check(!integrity::worker().thread.joinable(), "plugin shutdown has joined its worker");
    }
    if (mkfifo((dir + "/fake-helper").c_str(), 0600) == 0) {
        filecache::Hash hash{};
        check(!integrity::hashFile(dir + "/fake-helper", hash), "a nonregular file does not block the worker");
        unlink((dir + "/fake-helper").c_str());
    } else {
        check(false, "could not create nonregular test fixture");
    }
    std::remove((dir + "/mod.toml").c_str());
    std::remove(dir.c_str());
    std::printf(g_failed ? "integrity linux unit FAILED\n" : "integrity linux unit OK\n");
    return g_failed ? 1 : 0;
}
