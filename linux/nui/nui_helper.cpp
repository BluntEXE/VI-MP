// SPDX-License-Identifier: GPL-3.0-or-later
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <mutex>
#include <set>
#include <thread>

#include "include/base/cef_callback.h"
#include "include/base/cef_compiler_specific.h"
#include "include/cef_app.h"
#include "include/cef_client.h"
#include "include/cef_parser.h"
#include "include/cef_scheme.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/wrapper/cef_helpers.h"
#include "include/wrapper/cef_stream_resource_handler.h"

#include "bgra.h"
#include "nui_core.hpp"
#include "nui_page.hpp"

using namespace vimp_nui;

namespace {

constexpr int kFrameRate = 60;
constexpr const char *kRootUrl = "vnui://nui/";
constexpr const char *kPostMessage = "vimp";

int g_w = 1920, g_h = 1080;
int g_outFd = STDOUT_FILENO;
CefRefPtr<CefBrowser> g_browser;
std::vector<uint8_t> g_prev;
vimp::nui::BgraStaging g_picture(8192u * 8192u);

struct Resource {
    std::string name;
    std::map<std::string, std::string> files;
};
// Written on the UI thread, read by the scheme handler on the IO thread.
std::mutex g_filesMu;
std::map<std::string, Resource> g_res;
std::map<std::string, std::map<std::string, std::string>> g_personal;
bool g_rootReady = false;
std::vector<std::string> g_waiting;
int g_buttons = 0;

void say(const std::string &s) {
    std::fprintf(stderr, "%s\n", s.c_str());
    std::fflush(stderr);
}

struct Writer {
    std::mutex mu;
    std::condition_variable cv;
    std::deque<std::string> control;
    std::vector<uint8_t> rgba;
    Rect pending;
    bool stop = false;

    void post(std::string frame) {
        {
            std::lock_guard<std::mutex> lk(mu);
            control.push_back(std::move(frame));
        }
        cv.notify_one();
    }

    void addPixels(const Rect &r, const uint8_t *bgra, size_t stride) {
        std::lock_guard<std::mutex> lk(mu);
        if (rgba.size() != static_cast<size_t>(g_w) * g_h * 4) rgba.assign(static_cast<size_t>(g_w) * g_h * 4, 0);
        for (int y = 0; y < r.h; ++y) {
            const Rect row{r.x, r.y + y, r.w, 1};
            toStraightRgba(bgra, stride, row, rgba.data() + (static_cast<size_t>(r.y) + y) * g_w * 4 + static_cast<size_t>(r.x) * 4);
        }
        if (pending.empty()) {
            pending = r;
        } else {
            const int x0 = std::min(pending.x, r.x), y0 = std::min(pending.y, r.y);
            const int x1 = std::max(pending.x + pending.w, r.x + r.w), y1 = std::max(pending.y + pending.h, r.y + r.h);
            pending = {x0, y0, x1 - x0, y1 - y0};
        }
        cv.notify_one();
    }

    static bool writeAll(const char *p, size_t n) {
        while (n) {
            const ssize_t w = ::write(g_outFd, p, n);
            if (w < 0) {
                if (errno == EINTR) continue;
                return false;
            }
            p += w;
            n -= static_cast<size_t>(w);
        }
        return true;
    }

    void run() {
        for (;;) {
            std::string frame;
            Rect r;
            std::string pixels;
            {
                std::unique_lock<std::mutex> lk(mu);
                cv.wait(lk, [&] { return stop || !control.empty() || !pending.empty(); });
                if (stop) return;
                if (!control.empty()) {
                    frame = std::move(control.front());
                    control.pop_front();
                } else {
                    r = pending;
                    pending = {};
                    pixels.resize(static_cast<size_t>(r.w) * r.h * 4);
                    for (int y = 0; y < r.h; ++y)
                        std::memcpy(&pixels[static_cast<size_t>(y) * r.w * 4],
                                    rgba.data() + (static_cast<size_t>(r.y) + y) * g_w * 4 + static_cast<size_t>(r.x) * 4,
                                    static_cast<size_t>(r.w) * 4);
                }
            }
            if (frame.empty()) {
                const uint32_t rect[4] = {static_cast<uint32_t>(r.x), static_cast<uint32_t>(r.y), static_cast<uint32_t>(r.w), static_cast<uint32_t>(r.h)};
                frame = encode(FROM_PIXELS, {std::string_view(reinterpret_cast<const char *>(rect), sizeof rect), pixels});
            }
            if (!writeAll(frame.data(), frame.size())) _exit(0);
        }
    }
} g_out;

void runJs(const std::string &js) {
    if (!g_rootReady || !g_browser) {
        g_waiting.push_back(js);
        return;
    }
    g_browser->GetMainFrame()->ExecuteJavaScript(js, kRootUrl, 0);
}

std::string shimFor(const std::string &name) {
    std::string s = kShimJs;
    const std::string key = "__RES__";
    for (size_t at = s.find(key); at != std::string::npos; at = s.find(key, at)) {
        const std::string v = jsString(name);
        s.replace(at, key.size(), v);
        at += v.size();
    }
    return s;
}

std::string normalizePathKeepCase(const std::string &uriPath) {
    std::string p = uriPath.substr(0, uriPath.find_first_of("?#"));
    std::string d;
    for (size_t i = 0; i < p.size(); ++i) {
        if (p[i] == '%' && i + 2 < p.size() && std::isxdigit(static_cast<unsigned char>(p[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(p[i + 2]))) {
            d.push_back(static_cast<char>(std::stoi(p.substr(i + 1, 2), nullptr, 16)));
            i += 2;
        } else {
            d.push_back(p[i]);
        }
    }
    size_t start = 0;
    while (start < d.size() && d[start] == '/') ++start;
    return d.substr(start);
}

// One `Range: bytes=a-b`, `a-` or `-n` against a file, as cli/src/nui.rs reads it: 206 with [from, from + count),
// 416 when nothing of the file is asked for, 200 (the whole file) for anything else.
int byteRange(const std::string &header, size_t total, size_t &from, size_t &count) {
    if (header.rfind("bytes=", 0) != 0 || header.find(',') != std::string::npos) return 200;
    const size_t dash = header.find('-');
    if (dash == std::string::npos) return 200;
    const auto number = [&](size_t a, size_t b, size_t &out) {
        const auto r = std::from_chars(header.data() + a, header.data() + b, out);
        return r.ec == std::errc{} && r.ptr == header.data() + b;
    };
    size_t first = 0, last = 0;
    const bool hasFirst = dash > 6, hasLast = dash + 1 < header.size();
    if ((!hasFirst && !hasLast) || (hasFirst && !number(6, dash, first)) || (hasLast && !number(dash + 1, header.size(), last))) return 200;
    if (!hasFirst) {
        if (last == 0 || total == 0) return 416;
        count = std::min(last, total);
        from = total - count;
        return 206;
    }
    if (first >= total || (hasLast && last < first)) return 416;
    from = first;
    count = (hasLast ? std::min(last, total - 1) : total - 1) - first + 1;
    return 206;
}

struct SchemeFactory : CefSchemeHandlerFactory {
    CefRefPtr<CefResourceHandler> Create(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, const CefString &, CefRefPtr<CefRequest> req) override {
        const std::string uri = req->GetURL();
        const size_t hostAt = uri.find("//");
        std::string host, path;
        if (hostAt != std::string::npos) {
            const size_t slash = uri.find('/', hostAt + 2);
            host = lower(uri.substr(hostAt + 2, slash == std::string::npos ? std::string::npos : slash - hostAt - 2));
            path = slash == std::string::npos ? "/" : uri.substr(slash);
        }
        std::string body, mime, csp;
        bool found = false, sandboxedOrigin = false;
        std::lock_guard<std::mutex> lk(g_filesMu);
        if (host == "personal") {
            const std::string rest = normalizePathKeepCase(path);
            const size_t slash = rest.find('/');
            const std::string name = slash == std::string::npos ? "" : rest.substr(0, slash);
            const std::string file = slash == std::string::npos ? "" : rest.substr(slash + 1);
            auto it = g_personal.find(name);
            if (validPersonalName(name) && validFilePath(file) && it != g_personal.end()) {
                auto f = it->second.find(file);
                if (f != it->second.end()) {
                    body = f->second;
                    mime = mimeFor(file);
                    csp = personalCsp(name);
                    sandboxedOrigin = req->GetHeaderByName("Origin").ToString() == "null";
                    found = true;
                }
            }
        } else if (host == "nui") {
            body = kRootHtml;
            mime = "text/html; charset=utf-8";
            found = true;
        } else if (host.rfind("cfx-nui-", 0) == 0) {
            auto res = g_res.find(host.substr(8));
            const std::string key = normalizePath(path);
            if (res != g_res.end() && !key.empty()) {
                auto f = res->second.files.find(key);
                if (f != res->second.files.end()) {
                    body = f->second;
                    mime = mimeFor(key);
                    if (mime.rfind("text/html", 0) == 0) body = injectShim(rewriteNuiUrls(body), shimFor(res->second.name));
                    else if (mime.rfind("text/css", 0) == 0) body = rewriteNuiUrls(body);
                    found = true;
                }
            }
        }
        CefResponse::HeaderMap headers;
        if (!csp.empty()) headers.emplace("Content-Security-Policy", csp);
        if (sandboxedOrigin) headers.emplace("Access-Control-Allow-Origin", "null");
        // CEF takes the type and the charset apart.
        const size_t semi = mime.find(';');
        const std::string type = found ? mime.substr(0, semi) : "text/plain";
        if (found && semi != std::string::npos) headers.emplace("Content-Type", mime);
        int status = found ? 200 : 404;
        if (found) {
            headers.emplace("Accept-Ranges", "bytes");
            size_t from = 0, count = 0;
            const size_t total = body.size();
            status = byteRange(req->GetHeaderByName("Range").ToString(), total, from, count);
            if (status == 206) {
                headers.emplace("Content-Range", "bytes " + std::to_string(from) + "-" + std::to_string(from + count - 1) + "/" + std::to_string(total));
                body = body.substr(from, count);
            } else if (status == 416) {
                headers.emplace("Content-Range", "bytes */" + std::to_string(total));
                body.clear();
            }
        }
        // CefStreamReader::CreateForData borrows the bytes, so this reader owns them.
        struct Owned : CefReadHandler {
            std::string data;
            size_t at = 0;
            size_t Read(void *ptr, size_t size, size_t n) override {
                const size_t items = std::min(n, (data.size() - at) / size);
                std::memcpy(ptr, data.data() + at, items * size);
                at += items * size;
                return items;
            }
            int Seek(int64_t off, int whence) override {
                const int64_t to = off + (whence == SEEK_CUR ? static_cast<int64_t>(at) : whence == SEEK_END ? static_cast<int64_t>(data.size()) : 0);
                if (to < 0 || to > static_cast<int64_t>(data.size())) return -1;
                at = static_cast<size_t>(to);
                return 0;
            }
            int64_t Tell() override { return static_cast<int64_t>(at); }
            int Eof() override { return at >= data.size(); }
            bool MayBlock() override { return false; }
            IMPLEMENT_REFCOUNTING(Owned);
        };
        CefRefPtr<Owned> owned = new Owned;
        owned->data = std::move(body);
        CefRefPtr<CefStreamReader> stream = CefStreamReader::CreateForHandler(owned);
        return new CefStreamResourceHandler(status, status == 404 ? "Not Found" : status == 416 ? "Range Not Satisfiable" : status == 206 ? "Partial Content" : "OK", type, headers, stream);
    }
    IMPLEMENT_REFCOUNTING(SchemeFactory);
};

void openExternal(const std::string &url) {
    static std::chrono::steady_clock::time_point last{};
    if (!externalLinkAllowed(url)) {
        say("nui: not opening " + url.substr(0, 200) + ": only https, http and discord links");
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (now - last < std::chrono::seconds(1)) return;
    last = now;
    const char *env = std::getenv("VIMP_NUI_OPENER");
    const std::string opener = env && *env ? env : "xdg-open";
    char *argv[3] = {const_cast<char *>(opener.c_str()), const_cast<char *>(url.c_str()), nullptr};
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    pid_t pid = 0;
    const int rc = posix_spawnp(&pid, opener.c_str(), &fa, nullptr, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    if (rc) say("nui: could not open " + url + ": " + std::strerror(rc));
    else std::thread([pid] { ::waitpid(pid, nullptr, 0); }).detach();
}

void onRootMessage(const std::string &json) {
    CefRefPtr<CefValue> v = CefParseJSON(json, JSON_PARSER_RFC);
    if (!v || v->GetType() != VTYPE_DICTIONARY) return;
    CefRefPtr<CefDictionaryValue> d = v->GetDictionary();
    auto prop = [&](const char *name) -> std::string {
        switch (d->GetType(name)) {
        case VTYPE_STRING: return d->GetString(name);
        case VTYPE_INT: return std::to_string(d->GetInt(name));
        case VTYPE_DOUBLE: return std::to_string(static_cast<long long>(d->GetDouble(name)));
        default: return std::string();
        }
    };
    const std::string t = prop("t");
    if (t == "root_ready") {
        g_rootReady = true;
        for (const std::string &js : g_waiting) runJs(js);
        g_waiting.clear();
        g_out.post(encode(FROM_HELLO, {}));
    } else if (t == "call") {
        const std::string res = prop("res"), name = prop("name"), body = prop("body"), id = prop("id");
        g_out.post(encode(FROM_CALL, {res, name, body, id}));
    } else if (t == "log") {
        const std::string res = prop("res"), msg = prop("msg"), stack = prop("stack");
        if (stack.empty()) g_out.post(encode(FROM_LOG, {res, msg}));
        else g_out.post(encode(FROM_LOG, {res, msg, stack}));
    } else if (t == "console") {
        g_out.post(encode(FROM_CONSOLE, {prop("res"), prop("lv"), prop("msg")}));
    } else if (t == "open_url") {
        openExternal(prop("url"));
    }
}

unsigned buttonMask() {
    unsigned m = 0;
    if (g_buttons & 1) m |= EVENTFLAG_LEFT_MOUSE_BUTTON;
    if (g_buttons & 2) m |= EVENTFLAG_RIGHT_MOUSE_BUTTON;
    if (g_buttons & 4) m |= EVENTFLAG_MIDDLE_MOUSE_BUTTON;
    return m;
}

// Chromium takes the click count from its host: a press of the same button soon after and near the last one counts up.
int clickCount(int b, int x, int y) {
    static std::chrono::steady_clock::time_point at{};
    static int lastB = 0, lastX = 0, lastY = 0, count = 0;
    const auto now = std::chrono::steady_clock::now();
    const bool again = b == lastB && std::abs(x - lastX) <= 4 && std::abs(y - lastY) <= 4 && now - at < std::chrono::milliseconds(500);
    count = again ? count % 3 + 1 : 1;
    at = now;
    lastB = b;
    lastX = x;
    lastY = y;
    return count;
}

void sendMouse(const std::string &kind, int x, int y, int b) {
    if (!g_browser) return;
    auto host = g_browser->GetHost();
    CefMouseEvent e;
    e.x = x;
    e.y = y;
    e.modifiers = buttonMask();
    if (kind == "m") {
        host->SendMouseMoveEvent(e, false);
    } else if (kind == "w") {
        if (b) host->SendMouseWheelEvent(e, 0, b * 120);
    } else if ((kind == "d" || kind == "u") && b >= 1 && b <= 3) {
        const int bit = b == 1 ? 1 : b == 2 ? 2 : 4;
        host->SendMouseMoveEvent(e, false);
        if (kind == "d") g_buttons |= bit;
        else g_buttons &= ~bit;
        e.modifiers = buttonMask();
        static int count = 1;
        if (kind == "d") count = clickCount(b, x, y);
        host->SendMouseClickEvent(e, b == 1 ? MBT_LEFT : b == 2 ? MBT_RIGHT : MBT_MIDDLE, kind == "u", count);
    }
}

void sendKey(cef_key_event_type_t type, int vk, int native, char16_t ch, uint32_t modifiers = 0) {
    if (!g_browser) return;
    CefKeyEvent k;
    k.type = type;
    k.windows_key_code = vk;
    k.native_key_code = native;
    k.modifiers = modifiers;
    k.character = k.unmodified_character = ch;
    g_browser->GetHost()->SendKeyEvent(k);
}

void sendVk(int vk, bool down) {
    // The X keycode of each key, which is what Chromium makes KeyboardEvent.code from.
    static const std::map<int, int> native = {{8, 22},  {9, 23},   {13, 36},  {27, 9},   {33, 112}, {34, 117}, {35, 115},
                                              {36, 110}, {37, 113}, {38, 111}, {39, 114}, {40, 116}, {45, 118}, {46, 119}};
    const auto it = native.find(vk);
    if (it == native.end()) return;
    sendKey(down ? KEYEVENT_RAWKEYDOWN : KEYEVENT_KEYUP, vk, it->second, 0);
    if (down && vk == 13) sendKey(KEYEVENT_CHAR, vk, it->second, u'\r');
}

// The key a character sits on (US layout): a page tells keys apart by name (`key`, `code`, `keyCode`), which Chromium
// works out from the X keycode and the Windows virtual key. ponytail: other layouts type right but name the US key.
struct UsKey {
    int native = 0, vk = 0;
    bool shift = false;
};

UsKey usKey(char16_t c) {
    static const struct {
        const char *plain, *shifted;
        int first;
        int vk[13];
    } rows[] = {
        {"1234567890-=", "!@#$%^&*()_+", 10, {'1', '2', '3', '4', '5', '6', '7', '8', '9', '0', 189, 187}},
        {"qwertyuiop[]", "QWERTYUIOP{}", 24, {'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', 219, 221}},
        {"asdfghjkl;'`", "ASDFGHJKL:\"~", 38, {'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', 186, 222, 192}},
        {"\\zxcvbnm,./", "|ZXCVBNM<>?", 51, {220, 'Z', 'X', 'C', 'V', 'B', 'N', 'M', 188, 190, 191}},
        {" ", " ", 65, {' '}},
    };
    for (const auto &r : rows)
        for (int i = 0; r.plain[i]; ++i) {
            if (c == static_cast<unsigned char>(r.plain[i])) return {r.first + i, r.vk[i], false};
            if (c == static_cast<unsigned char>(r.shifted[i])) return {r.first + i, r.vk[i], true};
        }
    return {};
}

void sendText(const std::string &utf8) {
    for (const char16_t c : CefString(utf8).ToString16()) {
        if (c < 0x20 || c == 0x7f) continue;
        const UsKey k = usKey(c);
        const uint32_t mods = k.shift ? EVENTFLAG_SHIFT_DOWN : 0;
        sendKey(KEYEVENT_RAWKEYDOWN, k.vk, k.native, c, mods);
        sendKey(KEYEVENT_CHAR, c, k.native, c, mods);
        sendKey(KEYEVENT_KEYUP, k.vk, k.native, c, mods);
    }
}

void publish() {
    const std::vector<uint8_t> &px = g_picture.pixels();
    const int w = g_picture.width(), h = g_picture.height();
    if (w != g_w || h != g_h || px.size() != static_cast<size_t>(w) * h * 4) return;
    if (g_prev.size() != px.size()) g_prev.assign(px.size(), 0);
    const Rect box = diffBox(g_prev.data(), px.data(), w, h);
    if (box.empty()) return;
    g_out.addPixels(box, px.data(), static_cast<size_t>(w) * 4);
    std::memcpy(g_prev.data(), px.data(), px.size());
}

void handle(const Frame &f) {
    auto field = [&](size_t i) { return i < f.fields.size() ? f.fields[i] : std::string(); };
    switch (f.kind) {
    case TO_FILE: {
        const std::string key = lower(field(0)), path = normalizePath(field(1));
        if (key.empty() || path.empty()) return;
        std::lock_guard<std::mutex> lk(g_filesMu);
        Resource &r = g_res[key];
        if (r.name.empty()) r.name = field(0);
        r.files[path] = field(2);
        break;
    }
    case TO_PAGE: {
        const std::string key = lower(field(0));
        std::string path = field(1);
        while (!path.empty() && path[0] == '/') path.erase(0, 1);
        const std::string origin = "vnui://cfx-nui-" + key;
        runJs("__vimpPage(" + jsString(field(0)) + "," + jsString(origin + "/" + path) + "," + jsString(origin) + ")");
        break;
    }
    case TO_DROP: {
        const std::string key = lower(field(0));
        {
            std::lock_guard<std::mutex> lk(g_filesMu);
            g_res.erase(key);
        }
        runJs("__vimpDrop(" + jsString(field(0)) + ")");
        break;
    }
    case TO_MESSAGE: {
        std::string json = field(1);
        if (json.empty()) json = "null";
        runJs("__vimpMsg(" + jsString(field(0)) + "," + json + ")");
        break;
    }
    case TO_PFILE: {
        const std::string name = field(0), path = field(1);
        if (!validPersonalName(name) || !validFilePath(path)) return;
        std::lock_guard<std::mutex> lk(g_filesMu);
        g_personal[name][path] = field(2);
        break;
    }
    case TO_PPAGE: {
        const std::string name = field(0), path = field(1);
        if (!validPersonalName(name) || !validFilePath(path)) return;
        runJs("__vimpPPage(" + jsString(name) + "," + jsString("vnui://personal/" + name + "/" + path) + ")");
        break;
    }
    case TO_PDROP: {
        const std::string name = field(0);
        {
            std::lock_guard<std::mutex> lk(g_filesMu);
            g_personal.erase(name);
        }
        runJs("__vimpPDrop(" + jsString(name) + ")");
        break;
    }
    case TO_PMESSAGE: {
        std::string json = field(1);
        if (json.empty()) json = "null";
        if (validPersonalName(field(0))) runJs("__vimpPMsg(" + jsString(field(0)) + "," + json + ")");
        break;
    }
    case TO_DEVTOOLS:
        say("nui: DevTools has no window in this helper yet");
        break;
    case TO_REPLY: {
        const std::string id = field(0);
        if (id.empty() || id.find_first_not_of("0123456789") != std::string::npos) return;
        runJs("__vimpReply(" + id + "," + jsString(field(1)) + ")");
        break;
    }
    case TO_SIZE: {
        const int w = std::atoi(field(0).c_str()), h = std::atoi(field(1).c_str());
        if (w < 64 || h < 64 || w > 8192 || h > 8192 || (w == g_w && h == g_h)) break;
        {
            std::lock_guard<std::mutex> lk(g_out.mu);
            g_w = w;
            g_h = h;
            g_out.rgba.clear();
            g_out.pending = {};
        }
        g_prev.clear();
        if (g_browser) g_browser->GetHost()->WasResized();
        break;
    }
    case TO_FOCUS: {
        const bool kb = field(1) == "1", cu = field(2) == "1";
        runJs("__vimpFocus(" + jsString(field(0)) + "," + (kb ? "true" : "false") + "," + (cu ? "true" : "false") + ")");
        if (kb && g_browser) g_browser->GetHost()->SetFocus(true);
        break;
    }
    case TO_MOUSE: {
        const std::string kind = field(0);
        sendMouse(kind, std::atoi(field(1).c_str()), std::atoi(field(2).c_str()), std::atoi(field(3).c_str()));
        break;
    }
    case TO_KEY:
        sendVk(std::atoi(field(0).c_str()), field(1) == "1");
        break;
    case TO_TEXT:
        sendText(field(0));
        break;
    default:
        break;
    }
}

bool allowedInFrame(const std::string &uri) {
    const std::string scheme = lower(uri.substr(0, uri.find(':')));
    return scheme == "vnui" || scheme == "about" || scheme == "data" || scheme == "blob";
}

struct Client : CefClient, CefRenderHandler, CefLifeSpanHandler, CefRequestHandler, CefDisplayHandler {
    CefRefPtr<CefRenderHandler> GetRenderHandler() override { return this; }
    CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
    CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }
    CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }

    void GetViewRect(CefRefPtr<CefBrowser>, CefRect &r) override { r = CefRect(0, 0, g_w, g_h); }
    void OnPaint(CefRefPtr<CefBrowser>, PaintElementType type, const RectList &, const void *data, int w, int h) override {
        if (type == PET_VIEW ? g_picture.set_view(data, w, h) : g_picture.set_popup(data, w, h)) publish();
    }
    void OnPopupShow(CefRefPtr<CefBrowser>, bool show) override {
        if (g_picture.set_popup_visible(show)) publish();
    }
    void OnPopupSize(CefRefPtr<CefBrowser>, const CefRect &r) override {
        if (g_picture.set_popup_bounds({r.x, r.y, r.width, r.height})) publish();
    }
    void OnAfterCreated(CefRefPtr<CefBrowser> b) override {
        if (!g_browser) g_browser = b;
    }
    void OnBeforeClose(CefRefPtr<CefBrowser> b) override {
        if (g_browser && b->IsSame(g_browser)) g_browser = nullptr;
    }
    bool OnBeforePopup(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, int, const CefString &url, const CefString &,
                       CefLifeSpanHandler::WindowOpenDisposition, bool gesture, const CefPopupFeatures &, CefWindowInfo &,
                       CefRefPtr<CefClient> &, CefBrowserSettings &, CefRefPtr<CefDictionaryValue> &, bool *) override {
        if (gesture) openExternal(url);
        return true;
    }
    bool OnBeforeBrowse(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame, CefRefPtr<CefRequest> req, bool, bool) override {
        const std::string uri = req->GetURL();
        if (frame->IsMain()) return uri != kRootUrl;
        // A frame inside a page may show a web page (a video player), as on Windows. The page's own frame may not:
        // the root page would take what it says for the resource's.
        const bool nested = frame->GetParent() && !frame->GetParent()->IsMain();
        const std::string scheme = lower(uri.substr(0, uri.find(':')));
        return !allowedInFrame(uri) && !(nested && (scheme == "https" || scheme == "http"));
    }
    void OnRenderProcessTerminated(CefRefPtr<CefBrowser>, TerminationStatus, int, const CefString &) override {
        say("nui: the page process died, stopping");
        CefQuitMessageLoop();
    }
    bool OnConsoleMessage(CefRefPtr<CefBrowser>, cef_log_severity_t, const CefString &, const CefString &, int) override { return true; }
    bool OnProcessMessageReceived(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame, CefProcessId from, CefRefPtr<CefProcessMessage> msg) override {
        if (from != PID_RENDERER || msg->GetName() != kPostMessage || !frame->IsMain() || frame->GetURL() != kRootUrl) return false;
        onRootMessage(msg->GetArgumentList()->GetString(0));
        return true;
    }
    IMPLEMENT_REFCOUNTING(Client);
};

// window.webkit.messageHandlers.vimp.postMessage, which nui_page.hpp's root page posts to. Main frame only.
struct Post : CefV8Handler {
    bool Execute(const CefString &, CefRefPtr<CefV8Value>, const CefV8ValueList &args, CefRefPtr<CefV8Value> &, CefString &) override {
        if (args.size() != 1 || !args[0]->IsString()) return false;
        auto msg = CefProcessMessage::Create(kPostMessage);
        msg->GetArgumentList()->SetString(0, args[0]->GetStringValue());
        CefV8Context::GetCurrentContext()->GetFrame()->SendProcessMessage(PID_BROWSER, msg);
        return true;
    }
    IMPLEMENT_REFCOUNTING(Post);
};

struct App : CefApp, CefRenderProcessHandler {
    CefRefPtr<CefRenderProcessHandler> GetRenderProcessHandler() override { return this; }
    void OnRegisterCustomSchemes(CefRawPtr<CefSchemeRegistrar> r) override {
        r->AddCustomScheme("vnui", CEF_SCHEME_OPTION_STANDARD | CEF_SCHEME_OPTION_SECURE | CEF_SCHEME_OPTION_CORS_ENABLED |
                                       CEF_SCHEME_OPTION_FETCH_ENABLED);
    }
    void OnBeforeCommandLineProcessing(const CefString &, CefRefPtr<CefCommandLine> c) override {
        c->AppendSwitchWithValue("ozone-platform", "headless");
        c->AppendSwitchWithValue("use-angle", "gl-egl");
        c->AppendSwitch("ignore-gpu-blocklist");
        c->AppendSwitch("enable-gpu");
        c->AppendSwitch("disable-site-isolation-trials");
        c->AppendSwitchWithValue("disable-features", "IsolateOrigins,site-per-process");
        c->AppendSwitchWithValue("autoplay-policy", "no-user-gesture-required");
        c->AppendSwitch("disable-renderer-backgrounding");
        c->AppendSwitch("disable-background-timer-throttling");
    }
    void OnContextCreated(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame, CefRefPtr<CefV8Context> context) override {
        if (!frame->IsMain() || frame->GetURL() != kRootUrl) return;
        auto vimp = CefV8Value::CreateObject(nullptr, nullptr);
        vimp->SetValue("postMessage", CefV8Value::CreateFunction("postMessage", new Post), V8_PROPERTY_ATTRIBUTE_NONE);
        auto handlers = CefV8Value::CreateObject(nullptr, nullptr);
        handlers->SetValue("vimp", vimp, V8_PROPERTY_ATTRIBUTE_NONE);
        auto webkit = CefV8Value::CreateObject(nullptr, nullptr);
        webkit->SetValue("messageHandlers", handlers, V8_PROPERTY_ATTRIBUTE_NONE);
        context->GetGlobal()->SetValue("webkit", webkit, V8_PROPERTY_ATTRIBUTE_READONLY);
        // The root page posts objects; only strings cross to the browser process.
        CefRefPtr<CefV8Value> result;
        CefRefPtr<CefV8Exception> error;
        context->Eval("(()=>{const h=window.webkit.messageHandlers.vimp,post=h.postMessage;h.postMessage=o=>post(JSON.stringify(o))})()",
                      kRootUrl, 0, result, error);
    }
    IMPLEMENT_REFCOUNTING(App);
};

void onFrame(Frame f) { handle(f); }

void quit() { CefQuitMessageLoop(); }

void readStdin(int fd) {
    FrameReader in;
    char buf[65536];
    for (;;) {
        const ssize_t n = ::read(fd, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        in.feed(buf, static_cast<size_t>(n));
        Frame f;
        while (in.take(&f)) CefPostTask(TID_UI, base::BindOnce(&onFrame, std::move(f)));
        if (in.bad()) {
            say("nui: a bad frame on stdin, stopping");
            break;
        }
    }
    CefPostTask(TID_UI, base::BindOnce(&quit));
}

}  // namespace

NO_STACK_PROTECTOR int main(int argc, char **argv) {  // Chromium's forked children get a new canary
    CefMainArgs args(argc, argv);
    CefRefPtr<App> app = new App;
    if (const int code = CefExecuteProcess(args, app, nullptr); code >= 0) return code;

    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--size" && i + 1 < argc) {
            int w = 0, h = 0;
            if (std::sscanf(argv[++i], "%dx%d", &w, &h) == 2 && w > 0 && h > 0 && w <= 8192 && h <= 8192) {
                g_w = w;
                g_h = h;
            }
        }
    }
    // Chromium and its child processes print to stdout: the protocol keeps private copies of both pipes.
    const int inFd = fcntl(STDIN_FILENO, F_DUPFD_CLOEXEC, 3);
    g_outFd = fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 3);
    const int devNull = ::open("/dev/null", O_RDONLY);
    dup2(devNull, STDIN_FILENO);
    close(devNull);
    dup2(STDERR_FILENO, STDOUT_FILENO);
    signal(SIGPIPE, SIG_IGN);

    const char *run = std::getenv("XDG_RUNTIME_DIR");
    std::string profile = std::string(run && *run ? run : "/tmp") + "/vimp-nui-XXXXXX";
    if (!mkdtemp(profile.data())) {
        say("nui: no directory for the browser's files");
        return 2;
    }
    CefSettings s;
    s.windowless_rendering_enabled = true;
    s.log_severity = LOGSEVERITY_ERROR;
    CefString(&s.root_cache_path) = profile;
    if (!CefInitialize(args, s, app, nullptr)) {
        say("nui: Chromium could not start");
        return 2;
    }
    CefRegisterSchemeHandlerFactory("vnui", "", new SchemeFactory);
    CefWindowInfo w;
    w.SetAsWindowless(0);
    CefBrowserSettings b;
    b.windowless_frame_rate = kFrameRate;
    b.background_color = 0;
    CefBrowserHost::CreateBrowser(w, new Client, kRootUrl, b, nullptr, nullptr);

    std::thread writer([] { g_out.run(); });
    std::thread reader(readStdin, inFd);
    reader.detach();
    CefRunMessageLoop();
    {
        std::lock_guard<std::mutex> lk(g_out.mu);
        g_out.stop = true;
    }
    g_out.cv.notify_all();
    writer.detach();
    g_browser = nullptr;
    std::error_code ec;
    std::filesystem::remove_all(profile, ec);
    // ponytail: no CefShutdown, the process ends here and its children follow
    std::_Exit(0);
}
