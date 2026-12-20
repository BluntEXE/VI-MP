#!/usr/bin/env python3
"""Keep the public ViceHook service dependencies behind VI:MP's game-host adapters.

First-party production client sources only; third-party headers, preview and
test stubs are not the shipping client. This is a dependency regression check,
not a C++ compiler, runtime parity proof, or count of GTA natives. The known
SDK surface is sdk/inc/main.h at the release.yml pin.
When changing that pin review this list. No dependency or network required.
"""
import argparse
from collections import Counter
from pathlib import Path
import re
import sys

# Map each service to its single owning adapter; empty means not used by the
# client. The older WAIT macro names the same service as scriptWait.
ADAPTERS = {
    "gamehost/lifecycle_vicehook.cpp": "scriptRegister scriptUnregister scriptWait WAIT",
    "gamehost/vicehook_input.h": "keyboardHandlerRegister keyboardHandlerUnregister blockGameInput getPadState",
    "gamehost/vicehook_renderer.cpp": "drawRect drawText createTexture drawImage",
    "gamehost/vicehook_natives.cpp": "nativeInit nativePush64 nativeCall nativeExists",
    "gamehost/vicehook_spawn.cpp": "spawnPed spawnObject spawnVehicle",
    "gamehost/vicehook_runtime.cpp": "getGameVersion getHookVersion",
}
OWNERS = {s: path for path, services in ADAPTERS.items() for s in services.split()}
OWNERS.update(dict.fromkeys(("logLine", "showNotification", "getGameBase")))
# Existing checked engine-native calls and low-level client code are not new
# public GameHost services. Budgets allow removal, but not new files or growth.
LEGACY = {
    "actionprobe.h": {"vh::invoke": 4},
    "aimsync.h": {"vh::invoke": 6},
    "animsync.h": {"vh::invoke": 15, "getGameBase": 4},
    "blips.h": {"vh::invoke": 2},
    "boom.h": {"vh::invoke": 3},
    "carry.h": {"vh::invoke": 10},
    "clearworld.h": {"vh::invoke": 5, "getGameBase": 1},
    "combatsync.h": {"vh::invoke": 8, "getGameBase": 1},
    "crimesync.h": {"vh::invoke": 3},
    "drops.h": {"vh::invoke": 3},
    "freeroam.h": {"vh::invoke": 2, "getGameBase": 4},
    "gamescripts.h": {"vh::invoke": 5},
    "gearsync.h": {"vh::invoke": 17},
    "grimesync.h": {"vh::invoke": 9},
    "lookat.h": {"vh::invoke": 2},
    "mapreveal.h": {"vh::invoke": 2, "getGameBase": 1},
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
    "polishsync.h": {"vh::invoke": 12},
    "population.h": {"vh::invoke": 10},
    "scripts.cpp": {"nativeInit": 15, "nativePush64": 40, "nativeCall": 15},
    "slowmo.h": {"getGameBase": 1},
    "speechlog.h": {"vh::invoke": 3},
    "trafficsync.h": {"vh::invoke": 3},
    "vehsync.h": {"vh::invoke": 52, "getGameBase": 1},
    "vimp.cpp": {"vh::invoke": 84, "getGameBase": 6},
    "weaponsync.h": {"vh::invoke": 2, "getGameBase": 1},
    "worldsync.h": {"vh::invoke": 8},
}

# C++ lexical tokens: ignore comments and quoted/embedded script code, but
# retain literal tokens to recognize documented optional export lookups.
LEX = re.compile(
    r'(?P<skip>\s+|//[^\n]*(?:\\\n[^\n]*)*|/\*[\s\S]*?\*/)'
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


def violations(rel, source):
    seen = Counter()
    for name, where, explicit in references(source):
        if OWNERS.get(name) == rel:
            continue
        # These files define their own unqualified, namespace-local logLine.
        # A qualified or dynamically resolved SDK call is never exempt.
        if name == "logLine" and not explicit and rel in ("scripts.cpp", "vimp_stream.cpp"):
            continue
        seen[name] += 1
        limit = LEGACY.get(rel, {}).get(name, 0)
        if seen[name] > limit:
            yield f"client/{rel}:{where}: {name} outside its adapter (legacy limit {limit})"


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
        ("scripts.cpp", "nativeCall();" * 16, 1),
        ("future.h", "/* nativeCall(); */ auto fn = scriptRegister;", 1),
    ]
    for rel, sample, expected in checks:
        actual = list(violations(rel, sample))
        if len(actual) != expected:
            raise RuntimeError(f"self-test {rel}: {sample!r}: expected {expected}, got {actual}")
    print(f"GameHost dependency guard: {len(checks)} self-tests passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        self_test()
        return 0
    root = Path(__file__).resolve().parents[1] / "client"
    if not root.is_dir():
        raise SystemExit("Missing client directory; cannot audit")
    count, failed = 0, False
    for rel, path in production_sources(root):
        count += 1
        for failure in violations(rel, path.read_text(encoding="utf-8-sig")):
            failed = True
            print(failure, file=sys.stderr)
    if not count:
        raise SystemExit("No client sources; cannot audit")
    if not failed:
        print(f"GameHost dependency guard: {count} client source files checked")
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
