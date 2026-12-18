# Sync Plan In-Game Test Checklist (S35)

Every feature in Phases 0–6 is **on by default**, with no switch: it is tested in game on `develop` and verified via its 60-second `vimp.log` counter line. If it fails, it is fixed or removed. Each `HELLO_*` capability is negotiated with the player's game, so older games are served as before. The convars left below only tune a feature (a radius, a limit, a rate).

## Quick look: everything a player does, side by side

`ensure synctest` on the server, `vimp-bot --synctest --server <ip>:7788`, then `/synctest` in game (on foot).
You are taken to a runway of the airport and eleven bots line up in front of you, one lane each, over and over:
walk, run, sprint, standing jumps, running jumps, crouch, aiming at you, shooting, melee, a car driving and backing
up, and one getting in and out of its car (`server-data/resources/synctest/README.md`). Look for copies that slide,
lag, snap, float, skip an animation or stand in the wrong pose. It starts by itself 15 s after a player joins with
the bots there (`Config.autoStartAfter`), for unattended runs.

## Chat moderation

With two players, the `admin` and `chat` resources, and ACE rights for a moderator, verify `/mute` blocks the
target's ordinary chat while commands, voice and another player's chat still work. Verify `/unmute` restores chat.
Reconnect the target and verify its chat mute is gone. Repeat with an older compatible client. Custom resource
communication is not covered.

## Phase 0 — Network Transport & Scheduling (N1–N12)

| Id | `server.cfg` convar | Default | How to test | Pass criteria |
| --- | --- | --- | --- | --- |
| N1 | always on (`NET_BATCH`) | on | Join with 2+ players, inspect `net:` / `vimp-netbench` | Multi-item `REL_BATCH` & piggybacked ACKs; zero stalls |
| N2 | always on (retransmit timer, fast retransmit) | on | Test over lossy internet / `vimp-netbench --profile bad` | Lower event p99 and join time; zero stuck items |
| N3 | always on (`NET_QUANT`) | on | 2+ players driving & walking | ~29% lower `down_kbps`, no position jitter |
| N4 | removed (snapshot delta measured worse, see `docs/NETBENCH-PHASE0.md`) | - | - | - |
| N5 | always on; `set vimp_net_budget_kbps 256` tunes it | `512` | 32–64 bots + NPCs | Bandwidth stays near budget; near players stay smooth |
| N9 | `set vimp_delay_max_ms 700` | `400` | High-jitter/loss client | Lower `past_newest_%` and vehicle error |
| N10 | removed (congestion control measured worse, see `docs/NETBENCH-PHASE0.md`) | - | - | - |
| N11 | `set vimp_max_dgram_bytes 1200` | `1200` | Default MTU | No fragmentation |
| N12 | always on (`NET_TOKEN`) | on | Normal play + spoofed UDP packet | `spoof_dropped` increments on forged packet; normal play unaffected |

## Phase 1 — Cheap & Visible (S1–S8)

| Id | `server.cfg` convar | Default | 60 s log prefix | In-game test |
| --- | --- | --- | --- | --- |
| S1 | `set vimp_npc_outfit_ref 1` | `0` | `npcs:` | Already in develop; verify NPC copies match original clothes |
| S1b | `set vimp_player_outfit_ref 1` (off by default: `0`) | `1` | `outfit:` | Two players on NPC models (`SetPlayerModel`): each sees the other fully dressed, `outfit: player N: dressed from its outfit asset`; change clothes and the copy follows |
| S2/S3 | `set vimp_world on` | `on` | `world:` | Already in develop; verify `worldtime` and `worldweather` sync |
| S4 | always on | on | `objects:` | Break a street object; second player joins late and sees it broken. Walking around with nothing broken, the 60 s `objects:` line shows `sent 0` and the other game breaks nothing on its own. Walk 300 m away and back: the object is still broken |
| S5 | always on | on | `activity:` | A resource starts a scenario on the player (`TaskStartScenarioInPlaceHash`); the copy plays it where it stands and stops when the player leaves it |
| S6 | always on | on | `veh polish:` | Honk, toggle indicators, engine on remote car copy |
| D6 | always on | on | `veh polish:` | The driver honks: a short tap, then a long press. The others hear the copy's horn for as long as it is held (`ours: horn pressed` on the driver's side) |
| D15 | always on | on | `veh polish:` | In a convertible: lower the roof, then raise it. The others see the copy's roof go down and up (`roof lowered`, `roof raised`); a player who comes later sees it as it is. The driver's log says the roof states read (`convertible roof state`): 1 and 3 while it moves are what to confirm |
| D14 | always on | on | `veh polish:` | Set a car on fire (shoot its tank, or a molotov) with its driver in it, then let it burn out or put it out. The others see the copy burn as long as the car does (`on fire as its driver's`, `fire out as its driver's`), and see it blow up with it. Check that the flames look like a car fire, not a small one: the intensity (1.0) is not confirmed |
| D17 | always on | on | `veh polish:` | Drive a clean car off-road until it is dirty, then wash it. The others see the copy as dirty and as clean |
| D7 | always on | on | `veh polish:` | In a police car: siren on, then lights alone (sound off), then off. The others see and hear the copy's siren the same (`siren on with sound`, `on, lights alone`, `off`) |
| S7 | always on | on | `veh polish:` | Switch radio station as driver; verify station synced |
| S8 | always on | on | `veh polish:` | Lock/unlock doors, open hood/trunk; verify copy matches |

## Phase 2 — NPC Behavior & Handover (S9–S12)

| Id | `server.cfg` convar | Default | 60 s log prefix | In-game test |
| --- | --- | --- | --- | --- |
| S9 | always on | on | `npcs:` | Knock down or scare a shared NPC; remote copy reacts |
| S10 | `set vimp_npc_handover on` | `off` | `npcs:` | Owner walks away or disconnects; nearby player takes over NPC without respawn |
| S11 | always on | on | `npcs:` | Two players walk into same crowd; verify no double-spawned identical peds |
| N2 | always on | on | `npcs:` | Two players, far apart, each with people around: walk together. The player with the higher id sees their own people go and the other's take their place (`npcs: player N shares people too and has the lower id`); count the people within 50 m on both screens: the same people, not twice as many. Walk apart again: each game fills its own area |
| S12 | always on | on | `npcs:` | NPC seated in shared vehicle appears seated in remote copy |

## Phase 3 — Shared Traffic (S13–S16)

> Handing people and cars over (S10, S12, S16) is not available for now, and its convars are ignored. Traffic and
> parked cars are shared again, with one game making the cars where two players meet (T7).

| Id | `server.cfg` convar | Default | 60 s log prefix | In-game test |
| --- | --- | --- | --- | --- |
| S13 | always on (`set vimp_traffic_max 12`, `set vimp_traffic_radius 150` tune it) | on | `traffic:` | Driven ambient traffic shared up to `vimp_traffic_max` (12); its driver is seated in the copy when the driver is among the people shared (`vimp_npc_max`) |
| S14/S15 | always on (`set vimp_parked_max 16` tunes it) | on | `traffic:` | Parked cars shared up to `vimp_parked_max` (16); entering one matches existing entity |
| T3 | always on | on | `traffic:` | A gets into a parked car near B and drives off: B sees one car leave, none stays behind (`traffic: we got into parked car N we shared`). B gets into a parked car of A's: the server logs `a player's car now, no longer traffic`; B walks off and A, near it, takes it over like any player's car |
| T7 | always on | on | `traffic:` | Two players, far apart, walk together on a street with parked cars and traffic. The higher id sees its own cars go and the other's take their place (`traffic: player N shares cars too and has the lower id`); no two cars on the same parking spot, no car twice on the road. Walk apart again: each game fills its own area |
| S16 | `set vimp_traffic_handover on` | `off` | `traffic:` | Owner drives away; nearby player takes over traffic vehicle |

## Phase 4 — Police & Crime (S17–S21)

| Id | `server.cfg` convar | Default | 60 s log prefix | In-game test |
| --- | --- | --- | --- | --- |
| S17/S20/S21 | always on | on | `crime:` | Gain wanted stars (`NODE_WANTED`), trigger car alarm / robbery / register loot; late joiner sees state, double-loot blocked |
| S18/S19 | always on | on | `npcs:` | Armed/police NPCs show weapon and shots |

## Phase 5 — Player & Vehicle Polish (S22–S31)

| Id | `server.cfg` convar | Default | 60 s log prefix | In-game test |
| --- | --- | --- | --- | --- |
| S22 | always on | on | `polish:` | Reload weapon; remote copy plays reload |
| C16 | always on | on | `armour took` | Put on body armour, then let another player shoot you a few times. Your health does not drop until the armour is spent (`combat: hurt by player N: our armour took X of Y`); without armour every hit reaches your health as before |
| C5 | always on | on | `react:` | With three players: one shoots or punches another while you watch. The victim's copy cries out and is pushed a little away from the shooter (`react: ... cries, pushed away`). Your own hits are not doubled: the copy you hit shows the game's own reaction, and no `react:` line follows |
| C7 | `set vimp_melee_guarded on` to try it | `off` (`melee_guarded`) | `melee: guard` | Let another player punch you: you see their copy throw the blows; your health drops only by their real hits; if their copy grabs you it lets go at once (`melee: guard: we are grabbed`) |
| S23 | always on | on | `polish:` | Aim from a car; the copy leans out and aims at the same point (`TASK_DRIVE_BY`), stops when the player does, stays seated. Its shots are seen and heard from the car (`shot: ... fires from its car`) |
| L6–L8 | always on | on | `gear:` | The copy carries the player's weapons on its body; binoculars raised and a lit flashlight show; holding B on foot points |
| L12 | `set vimp_look_sync off` to turn it off | `on` (`look_sync`) | `look:` | Stand still and turn the camera left and right: the copy turns its head that way (not while aiming, in a vehicle, or with the camera behind you) |
| L14 | always on | on | `grime:` | Swim or stand in the rain, then get out: the other player sees your copy soaked, and drying as you do. Get hurt until your clothes show blood: your copy shows blood too (`grime: player N is bloody`); respawn or wash it off and the copy's blood goes. Dirt is not shared yet |
| F15 | always on | on | `teleport:` | Teleport (script, respawn): the copy appears there without sliding the way |
| F16 | always on | on | `slowmo:` | Caps Lock (the special ability), Shift or the weapon wheel never slow the game down in a session; the log says which button the game read (`Caps Lock down: ...`) and the keys down when the world slowed |
| #120 | `set vimp_big_map_key M`, `set vimp_map_reveal 1` | not set (`big_map_key`, `map_reveal`) | `map:` | M opens and closes the full map for every player, with nothing in their `vimp.ini`; the fog is lifted. A `big_map_key` of the player's own still wins |
| V6 | `set vimp_car_predict_ms 300` to tune it (`0`..`500`) | `300` | `car N: drawn` | Two players drive side by side at speed, then one pulls ahead, takes a bend and brakes hard. On each screen the other car is where its driver sees it (side by side is side by side, not a car length behind) and moves smoothly, with no lurch when a pose comes: `car N: drawn ... ms past its newest pose, ... ms behind the present` says about 0 ms behind on a normal line, and its steps eased in stay under a metre or two. Over a bad line (or a lost second) the car brakes to a stop, then is eased to where it is, not thrown there |
| S24–S26 | always on | on | `polish:` | Ride bike, boat, heli/plane with 2 players |
| F10 | always on | on | `stance:` | Get knocked down (a car, a blow, a fall that ragdolls you): the copy falls too and gets up when you do, where you are (`goes down (ragdoll)`, `is down`, `gets up`) |
| F9 | always on | on | `fall:` / `stance:` | Walk or run off a ledge or a roof (one storey, then higher): the copy falls from where you are and lands on its feet or rolls with you, not lying down (`falls: ...`, `its copy falls itself`, `lands (... s falling)`); if you ragdoll, it goes down with you. Your own log says `motion: ours falls` when your game tells the fall |
| S27 | always on | on | `polish:` | Crash car; deformation/detached parts synced |
| S28 | always on | on | `polish:` | Held props / hair / overlays synced |
| S29 | always on | on | `polish:` | Drop under 30 % health; the copy walks injured (native unchecked: a fault turns it off and logs it) |
| F17 | `set vimp_ladder_sync off` to turn it off | `on` (`ladder_sync`) | `ladder:` | Climb a ladder up and down: the copy climbs it with the ladder animation, not walking in the air or jumping up it |
| F11 | always on | on | `dive:` / `stance:` | Swim, then dive and swim under water, stop, come up: the copy dives where you are, at your depth, swims or floats still with you (`dives: MotionState_Diving_*`, `its copy is under water, diving`), and treads water when you surface |
| S30 | always on | on | `polish:` / `boom:` | Throw grenade; projectile and explosion seen by both |
| S31 | always on | on | `polish:` / `stance:` | Jump: the copy free falls (`TASK_SKY_DIVE`); open the chute: it opens its own (`TASK_PARACHUTE`); it lands and walks again |
| F13 | always on | on | `cover:` | Take cover behind a wall and a car, move along it, aim and shoot from it, leave it: the copy takes cover where you did. `cover:` says whether your own cover ran task 413 and whether the copy's took |
| L11 | always on | on | `voice: player N talks` | With the `voice` resource, two players face each other and one talks: the other sees the copy's mouth move while the voice is heard, and stop when it ends. Talk again with the copy respawned (die, rejoin). A `facial mood faulted` line means it turned itself off |

## Phase 6 — Stability & Diagnostics (S32–S34)

- **S32**: `cargo test -p vimp-server --test sim soak_one_hour_keeps_counters_bounded` passes (1 simulated hour, bounded queues & tables).
- **S33**: 32- and 64-player runs verified in `docs/NETBENCH-PHASE0.md`.
- **S34**: Set `set vimp_sync_scoreboard on` in `server.cfg` and press **F4** in game (`scoreboard_key` in `vimp.ini`, default `F4`) to log a live `scoreboard(F4):` summary of RTT, remotes, vehicles, NPCs, traffic, objects, and crime state.

## Phase 7 — Global Player Map Blips (S35)

Keep the feature off unless the server intentionally shares every live player's position with every participating
client. With two players and `ensure playerblips`, set `Config.Global = true` in `resources/playerblips/config.lua` and `restart playerblips`; put the players farther apart than
`vimp_range` and verify each sees a coordinate blip for the other. Walk into and back out of range and verify the
marker changes between the coordinate blip and the nearby-copy blip without duplication. Kill/respawn, disconnect,
and stop/restart `playerblips`; verify dead, stale, departed, and disabled-resource markers disappear. Check
`vimp.log` for the 60-second `blips: global summary` counters and zero errors. Repeat with an older client: it must
not receive `GLOBAL_BLIPS` datagrams. This game-level test remains required before enabling the convar by default.
