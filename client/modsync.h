// Mod parts fitted by scripts (SetVehicleModItem), the same in every game: the vehicle's owner tells the whole list in
// NODE_VEH_MODS, the server keeps it and gives it to whoever comes later, and every copy fits what differs. What the
// vehicle came with is the preset's (vehsync.h); only what a script asked for is in the list.
// Included by vimp.cpp after platesync.h. All engine calls run on the game thread.
//
// The game takes a fitted part one or two frames later, and well over a second on a computer out of video memory, so a
// slot that reads otherwise is not refused at once. Changing the parts of a vehicle every two or three frames closes the
// game (it still loads the ones before): a vehicle's parts change together, at least kGapMs apart, and of several
// changes of one slot in between only the last is made.
#pragma once

namespace modsync {
using vehmods::Entry;
using vehmods::List;
using vehmods::over;
using vehmods::same;
constexpr uint64_t kGapMs = 350, kRetryMs = 2000, kHoldMs = 10000;
constexpr int kTries = 3, kLooks = 10;
constexpr size_t kLost = 32;

struct Try {
    uint32_t slot = 0, item = 0;
    int tries = 0;
    uint64_t at = 0;
};

struct Car {
    Vehicle vehicle{};
    uint64_t model = 0;
    List confirmed, edits, sent;  // the server's list, what scripts here changed since, and what of it is on its way
    List stock, back;  // what a slot had before its first change here, and the slots to give that back to
    std::vector<Try> tries;
    uint16_t version = 0;
    uint64_t seen = 0, since = 0, checkAt = 0, putAt = 0, sentAt = 0;
    int sends = 0;
    bool mine = false;
    List wanted() const { return over(over(confirmed, sent), edits); }
    bool idle() const { return confirmed.empty() && edits.empty() && sent.empty() && back.empty(); }
};

struct State {
    bool active = false, off = false;
    std::unordered_map<uint16_t, Car> cars;
    // Loose ones the game took away. Far from the player it does that to a car it keeps, and brings it back with its
    // parts as a new vehicle: known again by its model and by having every one of them.
    std::vector<Car> lost;
    std::unordered_map<uint16_t, std::pair<int, uint64_t>> looks;  // our new cars: looks for them, and the next one
    std::vector<Car> loose;  // ours without a network id: not shared yet, or no longer
    uint64_t next = 0, report = 0;
    unsigned sentCount = 0, received = 0, applied = 0, refused = 0, errors = 0;
};
State state;

void ready() { state.active = true; }
// The server let go of a car of ours that is still in this game (we went far from it, the connection was lost): it
// keeps its parts here, and its next network id tells them all again.
void keep(const Car& c) {
    if (!c.mine || !c.vehicle.valid()) return;
    Car left;
    for (const Entry& e : c.wanted())
        if (e.slot) left.edits.push_back(e);
    if (left.edits.empty()) return;
    left.vehicle = c.vehicle;
    left.model = c.model;
    left.stock = c.stock;
    left.mine = true;
    for (Car& l : state.loose)
        if (l.vehicle == c.vehicle) { l = std::move(left); return; }
    state.loose.push_back(std::move(left));
}
void reset() {
    for (const auto& [_, c] : state.cars) keep(c);
    State fresh;
    fresh.off = state.off;
    fresh.loose = std::move(state.loose);
    fresh.lost = std::move(state.lost);
    state = std::move(fresh);
}
// Introduced again: its nodes follow.
inline void forget(uint16_t net) {
    state.cars.erase(net);
    state.looks.erase(net);
}
void gone(uint16_t net) {
    state.looks.erase(net);
    auto it = state.cars.find(net);
    if (it == state.cars.end()) return;
    keep(it->second);
    state.cars.erase(it);
}
bool ours(uint16_t net) {
    auto owner = g_netOwner.find(net);
    return owner != g_netOwner.end() && owner->second == g_myId;
}
void afterPreset(uint16_t net, uint64_t now) {
    auto it = state.cars.find(net);
    if (it == state.cars.end()) return;
    it->second.tries.clear();
    it->second.checkAt = now + 500;
}

uint32_t slotOf(uint32_t item) { return !state.off && modgame::on() ? modgame::slotOf(item) : 0; }

void onNode(uint16_t net, uint16_t version, const std::vector<uint8_t>& data) {
    if (!state.active || !net || !g_netOwner.count(net)) return;
    List list;
    if (!vehmods::decode(data, list, slotOf)) { ++state.errors; return; }
    Car& c = state.cars[net];
    if (c.version && (version == c.version || static_cast<uint16_t>(version - c.version) >= 0x8000)) return;
    const bool echo = !c.sent.empty() && same(list, over(c.confirmed, c.sent));
    // Somebody else was faster (a server script, the driver before): our own changes go on top of it.
    if (!echo) c.edits = over(c.sent, c.edits);
    c.sent.clear();
    c.sends = 0;
    // A slot that left the list gets the part it had before, as on a copy made from now on.
    for (const Entry& e : c.confirmed)
        if (e.slot && !vehmods::find(list, e.slot))
            if (const Entry* had = vehmods::find(c.stock, e.slot)) vehmods::put(c.back, *had);
    c.confirmed = std::move(list);
    c.version = version;
    c.checkAt = 0;
    ++state.received;
}

// The car a script means: nullptr when somebody else owns it (or `make` is false and nothing is known of it).
Car* carOf(Vehicle v, bool make) {
    bool shared = false;
    const uint16_t net = sharedVehicleNet(v, shared);
    if (net) {
        auto it = state.cars.find(net);
        if (it != state.cars.end() || !make || !ours(net)) return it != state.cars.end() && ours(net) ? &it->second : nullptr;
        return &state.cars[net];
    }
    for (Car& c : state.loose)
        if (c.vehicle == v) return &c;
    if (!make) return nullptr;
    state.loose.emplace_back();
    state.loose.back().vehicle = v;
    return &state.loose.back();
}

bool get(Vehicle v, uint32_t slot, uint32_t& item) {
    // A change of this very frame is not in the game yet: a script reads what it set.
    if (Car* c = carOf(v, false))
        if (const Entry* e = vehmods::find(c->edits, slot)) { item = e->item; return true; }
    if (state.off || !modgame::on() || !modgame::ready(v)) return false;
    item = modgame::read(v, slot);
    return true;
}

bool set(Vehicle v, uint32_t slot, uint32_t item) {
    if (!slot || state.off || !modgame::on() || (item && modgame::slotOf(item) != slot)) return false;
    Car* c = carOf(v, true);
    if (!c) return false;
    List next = c->wanted();
    vehmods::put(next, {slot, item});
    if (next.size() > vehmods::kMax) return false;
    vehmods::put(c->edits, {slot, item});
    c->tries.erase(std::remove_if(c->tries.begin(), c->tries.end(), [&](const Try& t) { return t.slot == slot; }), c->tries.end());
    c->checkAt = 0;
    return true;
}

Try& tryOf(Car& c, const Entry& e) {
    for (Try& t : c.tries)
        if (t.slot == e.slot) {
            if (t.item != e.item) t = {e.slot, e.item};
            return t;
        }
    c.tries.push_back({e.slot, e.item});
    return c.tries.back();
}

// Fits what differs. The changes of ours that the game has taken go to `settled`.
void fit(uint16_t net, Car& c, bool owner, uint64_t now, List& settled) {
    if (now < c.checkAt || now - c.putAt < kGapMs) return;
    if (!modgame::ready(c.vehicle)) { c.checkAt = now + 500; return; }
    bool put = false, open = false;
    for (const Entry& e : over(c.back, c.wanted())) {
        if (!e.slot) continue;
        const uint32_t have = modgame::read(c.vehicle, e.slot);
        Try& t = tryOf(c, e);
        const Entry* edit = vehmods::find(c.edits, e.slot);
        if (have == e.item) {
            if (t.tries && now - t.at >= kHoldMs) t.tries = 0;  // it held: a later loss gets its tries
            if (edit) settled.push_back(e);
            c.back.erase(std::remove(c.back.begin(), c.back.end(), e), c.back.end());
            continue;
        }
        if (t.tries >= kTries) {
            if (now - t.at < kRetryMs) { open = true; continue; }
            if (t.tries == kTries) {
                ++t.tries;
                ++state.refused;
                logf("veh mods: vehicle %u: item 0x%08X refused in slot 0x%08X (it has 0x%08X)", net, e.item, e.slot, have);
                c.back.erase(std::remove(c.back.begin(), c.back.end(), e), c.back.end());
                // The owner's car is what the others copy: a refused part leaves the list, or was never in it.
                if (owner && vehmods::find(c.confirmed, e.slot)) {
                    vehmods::put(c.edits, {e.slot, have});
                    open = true;
                } else if (owner) c.edits.erase(std::remove(c.edits.begin(), c.edits.end(), e), c.edits.end());
            }
            continue;
        }
        open = true;
        if (t.tries && now - t.at < kRetryMs) continue;
        ++t.tries;
        t.at = now;
        put = true;
        if (!vehmods::find(c.stock, e.slot)) c.stock.push_back({e.slot, have});
        if (!modgame::put(c.vehicle, e.slot, e.item)) {
            state.off = true;
            ++state.errors;
            logf("veh mods: off: fitting an item failed (guarded)");
            return;
        }
        ++state.applied;
    }
    if (put) c.putAt = now;
    c.checkAt = now + (put || open ? kGapMs : kHoldMs);
}

void push(uint16_t net, Car& c, uint64_t now) {
    if (c.sent.empty() || (c.sends && now - c.sentAt < kRetryMs)) return;
    const List list = over(c.confirmed, c.sent);
    if (list.size() > vehmods::kMax) { c.sent.clear(); ++state.errors; return; }
    // REL already repeats lost packets: this is for a revision the server's flood guard dropped.
    if (c.sends >= 3) {
        c.edits = over(c.sent, c.edits);
        c.sent.clear();
        c.sends = 0;
        c.checkAt = now + 30000;
        ++state.errors;
        return;
    }
    Item it;
    it.kind = ITEM_NODE;
    it.net = net;
    it.node = NODE_VEH_MODS;
    it.version = static_cast<uint16_t>(c.version + 1);
    it.data = vehmods::encode(list);
    g_relSend.push(it);
    c.sentAt = now;
    ++c.sends;
    ++state.sentCount;
}

// Has the game brought one of the lost cars back as this one? What scripts changed on it since does not count.
void find(uint16_t net, Vehicle v, uint64_t now, unsigned& budget) {
    auto& look = state.looks[net];
    if (look.first >= kLooks || now < look.second || !budget || !modgame::ready(v)) return;
    --budget;
    ++look.first;
    look.second = now + 1000;
    const uint64_t model = modgame::model(v);
    auto known = state.cars.find(net);
    const List since = known == state.cars.end() ? List{} : known->second.wanted();
    for (size_t i = state.lost.size(); i-- > 0;) {  // the latest first
        const Car& l = state.lost[i];
        if (l.model != model || !std::all_of(l.edits.begin(), l.edits.end(), [&](const Entry& e) {
                return vehmods::find(since, e.slot) || modgame::read(v, e.slot) == e.item;
            })) continue;
        Car& c = state.cars[net];
        for (const Entry& e : l.edits)
            if (!vehmods::find(since, e.slot)) c.edits.push_back(e);
        c.stock = over(c.stock, l.stock);
        c.checkAt = 0;
        state.lost.erase(state.lost.begin() + i);
        look.first = kLooks;
        return;
    }
}

void visit(uint16_t net, Vehicle v, uint64_t now, unsigned& budget) {
    if (!net || !v.valid()) return;
    const bool owner = ours(net);
    for (size_t i = 0; i < state.loose.size(); ++i)
        if (state.loose[i].vehicle == v) {  // it has its id now
            if (owner) {
                Car& c = state.cars[net];
                c.edits = over(state.loose[i].edits, c.edits);
                c.stock = over(c.stock, state.loose[i].stock);
                c.checkAt = 0;
            }
            state.loose.erase(state.loose.begin() + i);
            break;
        }
    if (owner && !state.lost.empty()) find(net, v, now, budget);
    auto it = state.cars.find(net);
    if (it == state.cars.end()) return;
    Car& c = it->second;
    c.seen = now;
    c.mine = owner;
    if (c.vehicle != v) {
        c.vehicle = v;
        c.model = modgame::model(v);
        c.tries.clear();
        c.since = now;
        c.checkAt = 0;
    }
    if (!owner) {
        c.edits.clear();
        c.sent.clear();
        c.sends = 0;
        // A copy takes its preset first (vehsync.h).
        if (now - c.since < 1500) return;
    }
    if (budget && now >= c.checkAt) {
        --budget;
        List settled;
        fit(net, c, owner, now, settled);
        if (owner && state.active && c.sent.empty() && !settled.empty() && !state.off) {
            for (const Entry& e : settled)
                c.edits.erase(std::remove(c.edits.begin(), c.edits.end(), e), c.edits.end());
            // Fitting it again changes nothing for the others.
            settled.erase(std::remove_if(settled.begin(), settled.end(), [&](const Entry& e) {
                const Entry* had = vehmods::find(c.confirmed, e.slot);
                return had && *had == e;
            }), settled.end());
            c.sent = std::move(settled);
        }
    }
    if (owner && state.active) push(net, c, now);
}

void step(uint64_t now) {
    if (state.off || now < state.next) return;
    state.next = now + 100;
    if (state.cars.empty() && state.loose.empty() && state.lost.empty()) return;
    if (!modgame::on()) return;
    unsigned budget = 4;
    for (const auto& [_, mv] : g_myVehicles) visit(mv.net, mv.veh, now, budget);
    for (const auto& [_, sv] : trafficsync::g.mine) visit(sv.net, sv.ref, now, budget);
    for (const auto& [net, rm] : g_remotes)
        if (rm.kind == ENTITY_VEHICLE && !rm.left && rm.spawned) visit(net, rm.ped, now, budget);
    for (size_t i = 0; i < state.loose.size();) {
        Car& c = state.loose[i];
        if (!modgame::exists(c.vehicle) || c.idle()) {
            if (c.model && !c.edits.empty()) {
                if (state.lost.size() >= kLost) state.lost.erase(state.lost.begin());
                state.lost.push_back(std::move(c));
                state.looks.clear();
            }
            state.loose.erase(state.loose.begin() + i);
            continue;
        }
        if (!c.model) c.model = modgame::model(c.vehicle);
        if (budget && now >= c.checkAt) {
            --budget;
            List settled;
            fit(0, c, true, now, settled);
        }
        ++i;
    }
    for (auto it = state.cars.begin(); it != state.cars.end();) {
        if (it->second.seen != now && !g_remotes.count(it->first)) {
            keep(it->second);
            it = state.cars.erase(it);
        } else ++it;
    }
    if (now >= state.report) {
        logf("veh mods: %zu vehicles, %zu not shared yet, sent %u, received %u, fitted %u, refused %u, errors %u", state.cars.size(),
             state.loose.size(), state.sentCount, state.received, state.applied, state.refused, state.errors);
        state.report = now + 60000;
    }
}
}  // namespace modsync
