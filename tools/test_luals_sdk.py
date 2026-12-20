#!/usr/bin/env python3
"""No-game regression for the generated SDK, using an installed LuaLS executable."""
import argparse
import json
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.dont_write_bytecode = True
import gen_luals_sdk as gen

EXAMPLE = gen.ROOT / "examples/luals-resource"


class MetadataTest(unittest.TestCase):
    def test_new_undocumented_global_would_fail_the_check(self):
        with patch.object(gen, "load_prelude_globals", return_value={"NewPublicNative": {"client"}, "Wait": {"shared"}}):
            self.assertEqual(gen.undocumented(gen.read_json("tools/vimp_api_docs.json")), ["NewPublicNative"])

    def test_generated_names_and_scope(self):
        api = gen.read_json("tools/vimp_api_docs.json")
        lib = gen.generate(api)
        self.assertEqual(lib, gen.generate(api))
        self.assertIn("---@return VimpModelKey", lib["shared"])
        self.assertIn("---@param model VimpModelKey|string", lib["client"])
        self.assertIn("function PlayerPedId()", lib["client"])
        self.assertNotIn("function PlayerPedId(", lib["shared"] + lib["server"])
        self.assertNotIn("function DropPlayer(", lib["shared"] + lib["client"])
        self.assertIn("function DropPlayer(", lib["server"])
        self.assertNotIn("function N_0x", lib["client"])


def run_luals(binary: str, root: pathlib.Path, temp: pathlib.Path) -> subprocess.CompletedProcess:
    return subprocess.run(
        [binary, f"--check={root}", "--checklevel=Warning",
         f"--logpath={temp / 'logs'}", f"--metapath={temp / 'meta'}"],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=30, check=False,
    )


def validate(binary: str):
    negative = {
        "client": ("DropPlayer(7, 'not a client API')\nSetPlayerModel(0, {})\n", {"undefined-global", "param-type-mismatch"}),
        "server": ("PlayerPedId()\nSetNuiFocus(true, true)\n", {"undefined-global"}),
        "shared": ("PlayerPedId()\nDropPlayer(7, 'not shared')\n", {"undefined-global"}),
    }
    model = (
        "---@type VimpModelKey\n"
        "local key = 0xFEDCBA9876543210\n"
        "SetPlayerModel(0, key)\n"
        "SetPlayerModel(0, '0xFEDCBA9876543210')\n"
    )
    with tempfile.TemporaryDirectory(prefix="vimp-luals-") as td:
        tmp = pathlib.Path(td)
        shutil.copytree(gen.OUTPUT, tmp / "sdk/luals")
        target = tmp / "examples/luals-resource"
        shutil.copytree(EXAMPLE, target)
        (target / "client/model_key.lua").write_text(model, encoding="utf-8")
        for side, (bad, expected) in negative.items():
            root = target / side
            good = run_luals(binary, root, tmp / f"{side}-good")
            if good.returncode or "no problems found" not in good.stdout:
                raise AssertionError(f"{side} example unexpectedly failed:\n{good.stdout}")
            (root / "negative.lua").write_text(bad, encoding="utf-8")
            wrong = run_luals(binary, root, tmp / f"{side}-negative")
            codes = set(re.findall(r"\(([a-z]+(?:-[a-z]+)+)\)\s*\n", wrong.stdout))
            if wrong.returncode != 1 or codes != expected or "negative.lua:1:" not in wrong.stdout or "negative.lua:2:" not in wrong.stdout:
                raise AssertionError(f"{side} negative fixture did not report exactly {expected}:\n{wrong.stdout}")
            print(f"{side}: clean normal fixture; both incorrect lines flagged ({', '.join(sorted(codes))})")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lua-language-server", help="optional path to the LuaLS checker binary")
    args = parser.parse_args()
    result = unittest.TextTestRunner(verbosity=2).run(unittest.defaultTestLoader.loadTestsFromTestCase(MetadataTest))
    if not result.wasSuccessful():
        return 1
    if args.lua_language_server:
        validate(args.lua_language_server)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
