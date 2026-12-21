// The client's mod parts (modsync.h, vehmods.h) with a simulated game: parts taken a while later, refused ones, parts
// that push another one out, two owners and a server that keeps the list.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <map>
#include <set>
#include <unordered_map>
#include <vector>
#include "vehmods.h"
#include "wire.h"
using namespace wire;

namespace {
struct Vehicle {
    int id = 0;
    bool valid() const { return id != 0; }
    bool operator==(Vehicle o) const { return id == o.id; }
    bool operator!=(Vehicle o) const { return id != o.id; }
};
struct { std::vector<Item> items; void push(Item it) { items.push_back(it); } } g_relSend;
struct Mine { uint16_t net; Vehicle veh; };
struct Copy { int kind; bool left, spawned; Vehicle ped; };
int g_myId = 1;
uint64_t g_now = 1000;
std::unordered_map<uint16_t, uint16_t> g_netOwner;
std::unordered_map<uint16_t, Mine> g_myVehicles;
std::unordered_map<uint16_t, Copy> g_remotes;
namespace trafficsync {
struct Traffic { uint16_t net; Vehicle ref; };
struct { std::unordered_map<uint16_t, Traffic> mine; } g;
}
uint16_t sharedVehicleNet(Vehicle v, bool& shared) {
    shared = true;
    for (auto& m : g_myVehicles) if (m.second.veh == v) return m.second.net;
    for (auto& r : g_remotes) if (r.second.ped == v) return r.first;
    shared = false;
    return 0;
}
void logf(const char*, ...) {}

// Item 1xx fits in slot 1, 2xx in slot 2, ... x99 is refused. The bumper (301) pushes the splitter (slot 4) out.
namespace modgame {
struct Late { int car; uint32_t slot, item; uint64_t at; };
std::map<int, std::map<uint32_t, uint32_t>> parts;
std::vector<Late> late;
std::set<int> bare;  // no mod component yet
uint64_t delay = 30;
std::map<std::pair<int, uint32_t>, std::vector<uint64_t>> puts;
bool on() { return true; }
bool exists(Vehicle v) { return parts.count(v.id) != 0; }
uint64_t model(Vehicle v) { return v.id < 100 ? 7 : 8; }
bool ready(Vehicle v) { return exists(v) && !bare.count(v.id); }
uint32_t slotOf(uint32_t item) { return item >= 100 && item < 900 ? item / 100 : 0; }
void run() {
    for (size_t i = 0; i < late.size();) {
        if (late[i].at > g_now) { ++i; continue; }
        const Late l = late[i];
        late.erase(late.begin() + i);
        if (l.item % 100 == 99 || (l.slot == 4 && parts[l.car][3] == 301)) continue;
        parts[l.car][l.slot] = l.item;
        if (l.item == 301) parts[l.car][4] = 0;
    }
}
uint32_t read(Vehicle v, uint32_t slot) { return parts[v.id][slot]; }
bool put(Vehicle v, uint32_t slot, uint32_t item) {
    puts[{v.id, slot}].push_back(g_now);
    if (!item) parts[v.id][slot] = 0;
    else late.push_back({v.id, slot, item, g_now + delay});
    return true;
}
}
#include "modsync.h"
void run(uint64_t ms) {
    for (const uint64_t end = g_now + ms; g_now < end; g_now += 50) {
        modgame::run();
        modsync::step(g_now);
    }
}
std::vector<uint8_t> list(vehmods::List l) { return vehmods::encode(l); }
}  // namespace

#define CHECK(...) do { if (!(__VA_ARGS__)) { std::printf("line %d: %s\n", __LINE__, #__VA_ARGS__); return 1; } } while (0)

int main() {
    using modsync::state;
    auto& sent = g_relSend.items;
    auto& parts = modgame::parts;
    const auto echo = [&](size_t i) { modsync::onNode(sent[i].net, sent[i].version, sent[i].data); };

    // The list on the wire, as proto/src/lib.rs has it.
    CHECK(list({{9, 0x01020304}, {5, 0}}) == std::vector<uint8_t>({1, 5, 0, 0, 0, 4, 3, 2, 1}));
    vehmods::List back;
    CHECK(vehmods::decode(list({{1, 101}, {2, 0}, {3, 301}}), back, modgame::slotOf) && vehmods::same(back, {{1, 101}, {2, 0}, {3, 301}}));
    CHECK(vehmods::decode(list({{1, 101}, {1, 102}}), back, modgame::slotOf) && vehmods::same(back, {{1, 102}}));
    CHECK(vehmods::decode(list({{0, 7}}), back, modgame::slotOf) && back[0].slot == 0 && list(back) == list({{0, 7}}));
    for (const std::vector<uint8_t>& bad : {std::vector<uint8_t>{}, {1}, {0, 1}, {2, 1, 0, 0, 0}, {0, 0, 0, 0, 0}}) CHECK(!vehmods::decode(bad, back, modgame::slotOf));

    // Before it is shared: fitted here, told once it has an id and the server answered.
    parts[10] = {{1, 105}};
    uint32_t item = 0;
    CHECK(!modsync::set({10}, 2, 101) && !modsync::set({10}, 0, 5) && !modsync::set({10}, 1, 7));
    CHECK(modsync::set({10}, 1, 101) && modsync::get({10}, 1, item) && item == 101);
    run(500);
    CHECK(parts[10][1] == 101 && state.loose.size() == 1);
    g_myVehicles[1] = {77, {10}};
    g_netOwner[77] = 1;
    run(500);
    CHECK(sent.empty() && state.loose.empty());  // an older server
    modsync::ready();
    state.cars[77].checkAt = 0;
    run(500);
    CHECK(sent.size() == 1 && sent[0].net == 77 && sent[0].node == NODE_VEH_MODS && sent[0].version == 1 && sent[0].data == list({{1, 101}}));
    run(2100);
    CHECK(sent.size() == 2 && sent[1].version == 1);  // no echo yet: again
    echo(1);
    run(3000);
    CHECK(sent.size() == 2);

    // Quick changes of one slot: at least kGapMs apart, the last one counts, one message.
    modgame::puts.clear();
    for (uint32_t i = 0; i < 20; ++i) { CHECK(modsync::set({10}, 2, 201 + i)); run(50); }
    run(1000);
    auto& at = modgame::puts[{10, 2}];
    for (size_t i = 1; i < at.size(); ++i) CHECK(at[i] - at[i - 1] >= modsync::kGapMs);
    CHECK(at.size() <= 5 && parts[10][2] == 220);
    echo(sent.size() - 1);
    run(1000);
    if (state.cars[77].sent.size()) echo(sent.size() - 1);
    CHECK(sent.back().data == list({{1, 101}, {2, 220}}));

    // Refused: a few tries, then left alone, and never told.
    size_t n = sent.size();
    CHECK(modsync::set({10}, 5, 599));
    run(12000);
    CHECK((modgame::puts[{10, 5}].size() == 3) && sent.size() == n && state.refused == 1 && state.cars[77].edits.empty());
    // A slow game: nothing is refused.
    modgame::delay = 1500;
    CHECK(modsync::set({10}, 6, 601));
    run(2200);
    CHECK(parts[10][6] == 601 && sent.size() == n + 1);
    echo(n);
    run(8000);
    modgame::delay = 30;
    CHECK(state.refused == 1 && sent.size() == n + 1);
    // The bumper pushes the splitter out: the list stops naming a splitter the car does not have.
    CHECK(modsync::set({10}, 4, 401));
    run(1000);
    echo(sent.size() - 1);
    CHECK(modsync::set({10}, 3, 301));
    run(1000);
    echo(sent.size() - 1);
    run(20000);
    echo(sent.size() - 1);
    CHECK(sent.back().data == list({{1, 101}, {2, 220}, {6, 601}, {3, 301}, {4, 0}}));
    n = sent.size();
    run(30000);
    CHECK(sent.size() == n);  // and that is the end of it

    // The game lost a part (a new preset): it comes back.
    parts[10][1] = 105;
    modsync::afterPreset(77, g_now);
    run(1500);
    CHECK(parts[10][1] == 101 && sent.size() == n);

    // A server script was faster than ours: both changes stay.
    const uint16_t v = state.cars[77].version;
    CHECK(modsync::set({10}, 7, 701));
    run(600);
    CHECK(sent.back().version == uint16_t(v + 1));
    modsync::onNode(77, uint16_t(v + 1), list({{1, 101}, {2, 202}}));
    run(1500);
    CHECK(sent.back().version == uint16_t(v + 2) && sent.back().data == list({{1, 101}, {2, 202}, {7, 701}}));
    CHECK(parts[10][2] == 202 && parts[10][7] == 701 && parts[10][6] == 0);  // slot 6 as it came
    echo(sent.size() - 1);
    // The server clears the list: the car is as it came.
    modsync::onNode(77, uint16_t(v + 3), list({}));
    run(3000);
    CHECK(parts[10][1] == 105 && parts[10][2] == 0 && parts[10][7] == 0);

    // Another player's car: fitted after its preset, never written by our scripts, never told by us.
    n = sent.size();
    parts[20] = {{1, 105}};
    modgame::bare.insert(20);
    g_netOwner[88] = 2;
    g_remotes[88] = {ENTITY_VEHICLE, false, true, {20}};
    modsync::onNode(88, 4, list({{1, 101}, {2, 0}, {0, 7}}));
    CHECK(!modsync::set({20}, 1, 102));
    run(1400);
    CHECK(parts[20][1] == 105);
    run(1000);
    CHECK(parts[20][1] == 105 && modgame::puts[{20, 1}].empty());  // no component: nothing is called
    modgame::bare.clear();
    run(1000);
    CHECK(parts[20][1] == 101);
    modsync::onNode(88, 3, list({{1, 103}}));  // older
    run(1000);
    CHECK(parts[20][1] == 101 && sent.size() == n);
    // We take its wheel: our change goes on top of what it had, the item we do not know included.
    g_remotes.clear();
    g_netOwner[88] = 1;
    g_myVehicles[2] = {88, {20}};
    CHECK(modsync::set({20}, 3, 302));
    run(1000);
    CHECK(sent.back().net == 88 && sent.back().version == 5 && sent.back().data == list({{1, 101}, {2, 0}, {0, 7}, {3, 302}}));

    // We go far from it and the server lets go of it: it keeps its parts, and its next id tells them all.
    echo(sent.size() - 1);
    run(500);
    n = sent.size();
    const auto next = [&](uint16_t net) {
        g_myVehicles.clear();
        g_netOwner.erase(88);
        run(1000);
        if (state.loose.size() != 1 || !state.cars.empty() || sent.size() != n) return false;
        g_netOwner[net] = 1;
        g_myVehicles[2] = {net, {20}};
        run(1500);
        return state.loose.empty() && sent.size() == n + 1 && sent.back().net == net && sent.back().version == 1 &&
               sent.back().data == list({{1, 101}, {2, 0}, {3, 302}});
    };
    modsync::gone(88);
    CHECK(next(89));
    echo(n);
    run(500);
    // The same when the connection was lost, and when this game let go of it first.
    n = sent.size();
    modsync::reset();
    modsync::ready();
    CHECK(next(90));
    echo(n);
    run(500);
    n = sent.size();
    CHECK(next(91));
    echo(n);
    run(500);
    // Handed to somebody else: what we knew of it is theirs to change now.
    n = sent.size();
    modsync::gone(91);
    CHECK(state.loose.size() == 1);
    g_myVehicles.clear();
    g_netOwner[91] = 2;
    g_remotes[91] = {ENTITY_VEHICLE, false, true, {20}};
    run(500);
    CHECK(state.loose.empty() && sent.size() == n);
    // A car that is gone from the game too is forgotten.
    g_remotes.clear();
    g_netOwner[88] = 1;
    g_myVehicles[2] = {88, {20}};
    CHECK(modsync::set({20}, 3, 303) && modsync::set({20}, 1, 101));
    run(500);
    modsync::gone(88);
    g_myVehicles.clear();
    CHECK(state.loose.size() == 1);
    const auto had = parts[20];
    parts.erase(20);
    run(500);
    CHECK(state.loose.empty() && state.lost.size() == 1);
    // The game brings it back as a new vehicle, its parts on it a while later; another model or other parts are not it.
    n = sent.size();
    g_netOwner[92] = g_netOwner[93] = g_netOwner[94] = 1;
    parts[21] = had;
    parts[21][3] = 302;
    parts[121] = had;
    g_myVehicles[2] = {92, {21}};
    g_myVehicles[3] = {93, {121}};
    run(3000);
    CHECK(state.cars.empty() && state.lost.size() == 1 && sent.size() == n);
    parts[22] = {};
    g_myVehicles[4] = {94, {22}};
    run(1500);
    CHECK(modsync::set({22}, 3, 304));  // a script was faster
    parts[22][1] = had.at(1);
    run(1000);
    CHECK(state.lost.empty() && sent.size() > n && sent.back().data == list({{3, 304}}));
    echo(sent.size() - 1);
    run(12000);
    echo(sent.size() - 1);
    CHECK(vehmods::same(state.cars[94].confirmed, {{1, 101}, {3, 304}}));
    parts[20] = had;
    g_myVehicles.clear();
    g_myVehicles[2] = {88, {20}};

    // No more than fits in a message.
    vehmods::List many;
    for (uint32_t i = 0; i < vehmods::kMax; ++i) many.push_back({0, 1000 + i});
    modsync::onNode(88, 9, list(many));
    CHECK(!modsync::set({20}, 4, 402));
    modsync::reset();
    CHECK(state.cars.empty() && !state.active);
    std::puts("modsync: ok");
    return 0;
}
