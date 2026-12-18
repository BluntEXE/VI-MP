// pausemenu_rows.h: what the VI:MP entry of the game's pause menu holds (pausemenu.h), and what its entries do.
//
// Escape > VI:MP has two pages, in the game's own style:
// - Servers: "Refresh the list", then the servers as the F2 menu lists them (lobby.h): the name, and the players and
//   ping on the right of it. Selecting one starts the game on it (lobby::join: vimp.exe checks first, then this game
//   closes and opens again on that server). The list is the one read last; it is read again when it is a minute old,
//   and the menu shows it the next time it opens.
// - Settings: the everyday rows of the F2 menu (page 0 of settings.h), each a choice stepped with left and right.
//   A step is saved to vimp.ini as from F2.
// The game rebuilds the pause menu each time it opens, so both show what is true then.
//
// The game's interface thread posts the events: they are queued here and done in frame(), on the script thread.
// Included by vimp.cpp inside its anonymous namespace, after settings.h (it uses lobby::, settings::, logf).
#pragma once

namespace pausemenu_rows {

namespace pm = modsdk::pause_menu;

constexpr size_t kServersPage = 0, kSettingsPage = 1;
constexpr size_t kMostServers = 40;  // the game's list scrolls, but the layout grows with every entry

struct Built {
    std::vector<serverlist::Server> servers;  // entry i + 1 of Servers
    std::vector<int> opts;                    // entry i of Settings: an index into settings::opts()
};

std::mutex g_mu;
Built g_built;                  // what the last pages built hold (the game shows those)
std::vector<pm::Event> g_queue;  // events not done yet

// ASCII only: the game's menu font may lack "·".
std::string serverValue(const serverlist::Server& s) {
    if (!s.online) return "offline";
    std::string v = std::to_string(s.players) + "/" + std::to_string(s.max) + "   " + std::to_string(s.ping) + " ms";
    if (s.locked) v += "   password";
    if (!s.same) v += "   other version";
    return v;
}

// On the thread that reads the layout: reads what the menu shows, changes nothing of the game.
std::vector<pm::Page> pages() {
    Built b;
    pm::Page servers{"Servers", {}};
    {
        std::lock_guard<std::mutex> lk(lobby::g_mu);
        b.servers = lobby::g_list;
        pm::Entry refresh;
        refresh.label = lobby::g_reading ? "Reading the server list..." : "Refresh the list";
        servers.entries.push_back(refresh);
    }
    if (b.servers.size() > kMostServers) b.servers.resize(kMostServers);
    for (const auto& s : b.servers) {
        pm::Entry e;
        const bool here = !lobby::g_on && s.addr == g_cfg.server;
        e.label = serverlist::title(s) + "   " + (here ? std::string("you are here") : serverValue(s));
        servers.entries.push_back(e);
    }
    pm::Page prefs{"Settings", {}};
    for (int at : settings::rows(0)) {
        settings::Opt& o = settings::opts()[static_cast<size_t>(at)];
        if (o.meter || o.choices.empty()) continue;
        pm::Entry e;
        e.label = o.restart ? std::string(o.label) + " (restart)" : o.label;
        if (o.button) {
            e.label = std::string(o.label) + ": " + o.choices[0].label;
        } else {
            if (o.choices.size() < 2 || o.choices.size() > pm::kMostChoices) continue;
            e.kind = pm::Entry::Kind::Choice;
            for (const auto& c : o.choices) e.choices.push_back(c.label);
            e.index = settings::indexOf(o, o.get());
            e.wrap = true;  // as F2 steps them
        }
        prefs.entries.push_back(e);
        b.opts.push_back(at);
    }
    std::lock_guard<std::mutex> lk(g_mu);
    g_built = std::move(b);
    return {servers, prefs};
}

// On the game's interface thread.
void event(const pm::Event& e) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_queue.size() < 64) g_queue.push_back(e);
}

// Every frame, on the script thread.
void frame(uint64_t now) {
    std::vector<pm::Event> todo;
    Built b;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_queue.empty()) return;
        todo.swap(g_queue);
        b = g_built;
    }
    for (const pm::Event& e : todo) {
        if (e.page == kServersPage && e.kind == pm::Event::Kind::Select) {
            if (e.entry == 0) {
                logf("pause menu: Refresh the list");
                lobby::refresh();
            } else if (e.entry - 1 < b.servers.size()) {
                logf("pause menu: %s picked", b.servers[e.entry - 1].addr.c_str());
                lobby::join(b.servers[e.entry - 1]);
            }
        } else if (e.page == kSettingsPage && e.entry < b.opts.size()) {
            settings::Opt& o = settings::opts()[static_cast<size_t>(b.opts[e.entry])];
            if (o.button ? e.kind == pm::Event::Kind::Select : e.kind == pm::Event::Kind::Adjust)
                settings::stepOpt(o, o.button ? 1 : e.direction);
        }
    }
    (void)now;
}

// Once, when the plugin starts: the list is read early (vimp.exe servers), so the first Escape already has it.
void start() {
    pausemenu::Hooks h;
    h.pages = pages;
    h.event = event;
    if (pausemenu::start(reinterpret_cast<uintptr_t>(getGameBase()), getGameVersion(), [](const char* line) { logf("%s", line); },
                         std::move(h)) &&
        !lobby::g_readAt)
        lobby::refresh();
}

// A list a minute old is read again while the pause menu is up, for the next time it opens.
void step(bool menuUp) {
    if (!pausemenu::on() || !menuUp) return;
    uint64_t t = GetTickCount64();
    if (!lobby::g_reading && (!lobby::g_readAt || t - lobby::g_readAt > 60000)) lobby::refresh();
}

}  // namespace pausemenu_rows
