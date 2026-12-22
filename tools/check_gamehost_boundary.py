#!/usr/bin/env python3
"""Keep the public ViceHook service dependencies behind VI:MP's game-host adapters.

First-party production client sources only; third-party headers, preview and
test stubs are not the shipping client. This is a dependency regression check,
not a C++ compiler, runtime parity proof, or count of GTA natives. The known
SDK surface is sdk/inc/main.h at the release.yml pin.
When changing that pin review this list. No dependency or network required.
"""
import argparse
import json
from collections import Counter, deque
from pathlib import Path
import re
import sys

# Map each service to the adapters that own it; empty means not used by the
# client. The older WAIT macro names the same service as scriptWait.
ADAPTERS = {
    "gamehost/lifecycle_vicehook.cpp": "scriptRegister scriptUnregister scriptWait WAIT",
    "gamehost/vicehook_input.h": "keyboardHandlerRegister keyboardHandlerUnregister blockGameInput getPadState",
    "gamehost/vicehook_renderer.cpp": "drawRect drawText createTexture drawImage",
    "gamehost/vicehook_natives.cpp": "nativeInit nativePush64 nativeCall nativeExists",
    "gamehost/vicehook_spawn.cpp": "spawnPed spawnObject spawnVehicle",
    "gamehost/vicehook_runtime.cpp": "getGameVersion getHookVersion",
}
ADAPTERS["gamehost/vicehook_script_cells.cpp"] = "nativeInit nativePush64 nativeCall"
OWNERS = {s: {p for p, group in ADAPTERS.items() if s in group.split()}
          for services in ADAPTERS.values() for s in services.split()}
OWNERS.update(dict.fromkeys(("logLine", "showNotification", "getGameBase"), ()))
# Existing checked engine-native calls and low-level client code are not new
# public GameHost services. Budgets allow removal, but not new files or growth.
LEGACY = {
    "actionprobe.h": {"vh::invoke": 4},
    "aimsync.h": {"vh::invoke": 7},
    "animsync.h": {"vh::invoke": 21, "getGameBase": 4},
    "blips.h": {"vh::invoke": 2},
    "boom.h": {"vh::invoke": 4},
    "carry.h": {"vh::invoke": 10},
    "clearworld.h": {"vh::invoke": 5, "getGameBase": 2},
    "combatsync.h": {"vh::invoke": 12, "getGameBase": 1},
    "crimesync.h": {"vh::invoke": 3},
    "dentrestore.h": {"vh::invoke": 2, "getGameBase": 2},
    "dentsample.h": {"getGameBase": 1},
    "drops.h": {"vh::invoke": 3},
    "freeroam.h": {"vh::invoke": 2, "getGameBase": 4},
    "gamescripts.h": {"vh::invoke": 5},
    "gearsync.h": {"vh::invoke": 17},
    "grimesync.h": {"vh::invoke": 12},
    "indoorsync.h": {"vh::invoke": 6},
    "localplate.h": {"getGameBase": 1},
    "lookat.h": {"vh::invoke": 2},
    "mapreveal.h": {"vh::invoke": 2, "getGameBase": 1},
    "movedsync.h": {"vh::invoke": 3},
    "npcsync.h": {"vh::invoke": 11},
    "objsync.h": {"vh::invoke": 3},
    "outfit_metaped.h": {"getGameBase": 1},
    "outfitsync.h": {"vh::invoke": 12, "getGameBase": 1},
    "passenger.h": {"vh::invoke": 26},
    "pausekeep.h": {"vh::invoke": 2, "getGameBase": 1},
    "paxtest.h": {"vh::invoke": 4},
    "pedactivity.h": {"vh::invoke": 10},
    "pedbody.h": {"getGameBase": 1},
    "pendingguard.h": {"getGameBase": 1},
    "playerbones.h": {"getGameBase": 1},
    "polishsync.h": {"vh::invoke": 13},
    "population.h": {"vh::invoke": 10},
    "propsync.h": {"vh::invoke": 7},
    "ridesync.h": {"vh::invoke": 6},
    "signtext.h": {"vh::invoke": 3, "getGameBase": 1},
    "slowmo.h": {"getGameBase": 1},
    "speechlog.h": {"vh::invoke": 3},
    "towsync.h": {"vh::invoke": 5},
    "trafficsync.h": {"vh::invoke": 3},
    "vehsync.h": {"vh::invoke": 58, "getGameBase": 1},
    "vimp.cpp": {"vh::invoke": 86, "getGameBase": 11},
    "weaponsync.h": {"vh::invoke": 2, "getGameBase": 1},
    "worldsync.h": {"vh::invoke": 8},
}

# C++ lexical tokens: ignore comments and quoted/embedded script code, but
# retain literal tokens to recognize documented optional export lookups.
LEX = re.compile(
    r'(?P<skip>\s+|//(?:\\\r?\n|[^\r\n])*|/\*[\s\S]*?\*/)'
    r'|(?P<raw>(?:u8|u|U|L)?R"(?P<delim>[^ ()\\\s]{0,16})\([\s\S]*?\)(?P=delim)")'
    r'|(?P<string>(?:u8|u|U|L)?"(?:\\[\s\S]|[^"\\])*")'
    r"|(?P<char>(?:u8|u|U|L)?'(?:\\[\s\S]|[^'\\])*')"
    r'|(?P<token>[A-Za-z_]\w*|::|->|.)'
)


def references(source):
    """Yield (service, line, explicitly qualified/dynamic) references."""
    line, previous, prior = 1, "", ""
    previous_line = 1
    stack = []  # whether the current call/parenthesis is an export lookup
    for m in LEX.finditer(source):
        val = m.group()
        where = line
        line += val.count("\n")
        if m.lastgroup == "skip":
            continue
        if val == "(":
            # WAIT is a function-like macro, also the name of an unrelated enum.
            if previous == "WAIT":
                yield "WAIT", previous_line, False
            stack.append(previous in ("GetProcAddress", "dlsym") or bool(stack and stack[-1]))
        elif val == ")" and stack:
            stack.pop()
        if m.lastgroup == "string" and stack and stack[-1]:
            symbol = val.partition('"')[2][:-1]
            if symbol in OWNERS:
                yield symbol, where, True
        elif val in OWNERS and val != "WAIT":
            # Ignore unrelated C++ member methods; global and bare references,
            # including function address-taking or aliases, are checked.
            if previous not in (".", "->"):
                yield val, where, previous == "::"
        elif val == "invoke" and previous == "::" and prior == "vh":
            yield "vh::invoke", where, True
        prior, previous = previous, val
        previous_line = where


# Operations whose direct callers have all been migrated. Other operations in
# the same domain remain visible in the inventory but are NOT forbidden.
MIGRATED = {
    "gamehost/vicehook_vehicle.cpp": {
        "VEHICLE::GET_VEHICLE_ENGINE_HEALTH", "VEHICLE::GET_VEHICLE_BODY_HEALTH",
        "VEHICLE::SET_VEHICLE_DOORS_LOCKED", "VEHICLE::SET_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME",
        "VEHICLE::SET_RANDOM_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME",
        "VEHICLE::SET_PARKED_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME",
    },
    "gamehost/vicehook_ped.cpp": {"PED::" + op for op in (
        "IS_PED_RAGDOLL", "IS_PED_JUMPING", "IS_PED_FALLING", "IS_PED_CLIMBING",
        "IS_PED_VAULTING", "_IS_PED_CLIMBING_LADDER", "IS_PED_SWIMMING", "IS_PED_SWIMMING_UNDER_WATER",
        "IS_PED_DUCKING", "IS_PED_SHOOTING", "IS_PED_IN_MELEE_COMBAT", "GET_PED_IS_BEING_GRAPPLED",
        "IS_PED_GETTING_INTO_A_VEHICLE", "IS_PED_IN_VEHICLE",
    )},
    "gamehost/vicehook_camera.cpp": {"CAM::IS_SCREEN_FADED_IN", "CAM::RENDER_SCRIPT_CAMS"},
}
DOMAIN_OWNER = {name: rel for rel, names in MIGRATED.items() for name in names}


# A partial domain is enforced only in the callers that have migrated. Other
# consumers remain visible without a giant line- or symbol-count allowlist.
ENTITY_READS = {"ENTITY::" + op for op in
                ("DOES_ENTITY_EXIST", "GET_ENTITY_COORDS", "GET_ENTITY_HEADING", "GET_ENTITY_SPEED")}
PARTIAL = {
    "gamehost/vicehook_ped.cpp": ({
        "PED::IS_PED_IN_ANY_VEHICLE", "PLAYER::PLAYER_PED_ID", "PLAYER::GET_PLAYER_INDEX",
    }, {"vimp.cpp", "ui.h"}),
    "gamehost/vicehook_entities.cpp": (ENTITY_READS, {
        "actionprobe.h", "blips.h", "boom.h", "lookat.h", "phone.h", "ui.h", "vimp.cpp",
    }),
}


def qualified_calls(source, domains):
    """Explicit DOMAIN::operation(...) syntax only; not AST or runtime coverage."""
    line = 1
    tail = deque(maxlen=3)
    for token in LEX.finditer(source):
        value = token.group()
        where = line
        line += value.count("\n")
        if token.lastgroup == "skip":
            continue
        if value == "(" and len(tail) == 3:
            (domain, start), (qualifier, _), (operation, _) = tail
            if domain in domains and qualifier == "::" and operation.isidentifier():
                yield f"{domain}::{operation}", start
        tail.append((value, where))


def findings(rel, source, domains):
    seen = Counter()
    for name, where, explicit in references(source):
        if rel in OWNERS.get(name, ()):
            kind = "owner"
        elif name == "logLine" and not explicit and rel in ("scripts.cpp", "vimp_stream.cpp"):
            kind = "local-homonym"
        else:
            seen[name] += 1
            kind = "legacy" if seen[name] <= LEGACY.get(rel, {}).get(name, 0) else "violation"
        yield ("service-reference", name, where, kind)
    for name, where in qualified_calls(source, domains):
        owner = DOMAIN_OWNER.get(name)
        if owner:
            kind = "owner" if rel == owner else "violation"
        else:
            kind = "unmigrated"
            for adapter, (operations, migrated_files) in PARTIAL.items():
                if name in operations:
                    if rel == adapter:
                        kind = "owner"
                    elif rel in migrated_files:
                        kind = "violation"
                    break
        yield ("qualified-call", name, where, kind)


def violations(rel, source, domains=()):
    for _, name, where, kind in findings(rel, source, domains):
        if kind == "violation":
            yield f"client/{rel}:{where}: {name} outside its adapter"


def production_sources(root):
    for path in sorted(root.rglob("*")):
        rel = path.relative_to(root)
        if (path.is_file() and path.suffix in (".h", ".hpp", ".c", ".cc", ".cpp", ".inc")
                and "third_party" not in rel.parts and not path.stem.endswith("_test")
                and rel.as_posix() != "ui_preview.cpp"):
            yield rel.as_posix(), path


def self_test():
    adapter = "gamehost/lifecycle_vicehook.cpp"
    checks = [
        (adapter, "::scriptRegister(mod, main);", 0),
        (adapter, "spawnVehicle(m, p, h, out);", 1),
        ("future.h", "auto f = &::drawRect;\n f();", 1),
        ("future.h", 'GetProcAddress(GetModuleHandleW(L"x"), "getPadState");', 1),
        ("future.h", '// scriptWait(0);\nR"html(drawRect(); "spawnPed")html";', 0),
        ("future.h", 'logf("drawRect"); obj.drawRect();', 0),
        ("scripts.cpp", 'logLine("test"); ::logLine("test");', 1),
        ("future.h", "vh :: invoke<int>(0);", 1),
        ("future.h", "WAIT(0); nativeExists(1);", 2),
        ("arm.h", "enum Action { WAIT }; Action a = WAIT;", 0),
        ("scripts.cpp", "nativeInit(0); nativePush64(0); nativeCall();", 3),
        ("gamehost/vicehook_script_cells.cpp", "nativeInit(0); nativePush64(0); nativeCall();", 0),
        ("gamehost/vicehook_script_cells.cpp", "nativeExists(0);", 1),
        ("future.h", "/* nativeCall(); */ auto fn = scriptRegister;", 1),
    ]
    for rel, sample, expected in checks:
        actual = list(violations(rel, sample))
        if len(actual) != expected:
            raise RuntimeError(f"self-test {rel}: {sample!r}: expected {expected}, got {actual}")
    sample = ('// CAM::WRONG();\n ::CAM /* x */ ::\n IS_SCREEN_FADED_IN (); '
              'R"x(CAM::HIDDEN())x"; CAM::OTHER; return PED::GET_X();')
    expected = [("CAM::IS_SCREEN_FADED_IN", 2), ("PED::GET_X", 3)]
    if list(qualified_calls(sample, {"CAM", "PED"})) != expected:
        raise RuntimeError("qualified-call lexical or source location regression")
    for rel, count in (("gamehost/vicehook_camera.cpp", 0), ("future.cpp", 1)):
        if len(list(violations(rel, sample, {"CAM", "PED"}))) != count:
            raise RuntimeError(f"qualified-call policy regression: {rel}")
    partial = "ENTITY::GET_ENTITY_COORDS(ped, 1);"
    for rel, expected in (("gamehost/vicehook_entities.cpp", "owner"),
                          ("ui.h", "violation"), ("legacy.h", "unmigrated")):
        if list(findings(rel, partial, {"ENTITY"})) != [("qualified-call", "ENTITY::GET_ENTITY_COORDS", 1, expected)]:
            raise RuntimeError(f"partial migration regression: {rel}")
    print(f"GameHost dependency guard: {len(checks) + 6} self-tests passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--inventory-json", action="store_true",
                        help="print all in-scope references, classifications and source locations as JSON")
    parser.add_argument("--repo", type=Path, default=Path(__file__).resolve().parents[1],
                        help="checkout to audit (e.g. a separate baseline worktree)")
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return 0
    root = args.repo.resolve() / "client"
    if not root.is_dir():
        raise SystemExit("Missing client directory; cannot audit")
    catalog = json.loads((root.parent / "docs/natives-named.json").read_text(encoding="utf-8"))
    domains = {entry["name"] for entry in catalog["namespaces"]}
    if not domains or any(name.split("::")[0] not in domains for name in DOMAIN_OWNER):
        raise SystemExit("Missing or incompatible native domain catalog")
    count, failed = 0, False
    rows = []
    totals = Counter()
    for rel, path in production_sources(root):
        count += 1
        for category, name, line, kind in findings(rel, path.read_text(encoding="utf-8-sig"), domains):
            totals[(category, kind)] += 1
            if args.inventory_json:
                rows.append(dict(path=f"client/{rel}", line=line, category=category, symbol=name, status=kind))
            if kind == "violation":
                failed = True
                print(f"client/{rel}:{line}: {name} outside its adapter", file=sys.stderr)
    if not count:
        raise SystemExit("No client sources; cannot audit")
    if args.inventory_json:
        print(json.dumps({"schema": 1, "source_files": count,
                          "scope": "shipping client source, lexical references; no alias expansion or runtime proof",
                          "totals": {f"{cat}/{kind}": n for (cat, kind), n in sorted(totals.items())},
                          "legacy_ceilings": LEGACY, "sites": rows}, sort_keys=True, indent=2))
    elif not failed:
        print(f"GameHost dependency guard: {count} client source files checked")
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
