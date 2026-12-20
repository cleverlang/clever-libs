"""Run with python3 -m unittest discover -s tools/ffi."""

import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from tools.ffi import ship


class TuningTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.pkg = Path(temp.name)
        (self.pkg / "clever.toml").write_text('[package]\nname = "sample"\n')
        self.entry = self.pkg / "src/api.clvr"
        self.tuning = self.pkg / "src/tuning/flags.clvr"
        self.tuning.parent.mkdir(parents=True)
        self.entry.write_text("package sample\n")
        self.source = "const MODE: U32 = 0 // default\nconst WIDE: Bool = true\n"
        self.tuning.write_text(self.source)

    def profiles(self, config):
        path = self.pkg / "ffi.toml"
        path.write_text(config)
        return ship.tuning_profiles(ship.parse_simple_toml(path))

    def test_targets_are_isolated_even_on_failure(self):
        profiles = self.profiles(
            "[tuning.allowed]\nMODE = [0, 1, 2]\n"
            "[tuning.linux-x86_64]\nMODE = 1\n"
            "[tuning.wasm]\nMODE = 2\nWIDE = false\n"
        )
        with ship.tuned_entry(self.pkg, self.entry, profiles["linux-x86_64"]) as native:
            self.assertTrue((native.parents[1] / "clever.toml").is_file())
            with self.assertRaises(RuntimeError):
                with ship.tuned_entry(self.pkg, self.entry, profiles["wasm"]) as wasm:
                    self.assertEqual(
                        (wasm.parent / "tuning/flags.clvr").read_text(),
                        "const MODE: U32 = 2 // default\nconst WIDE: Bool = false\n",
                    )
                    self.assertEqual(self.tuning.read_text(), self.source)
                    raise RuntimeError("build failed")
            self.assertFalse(wasm.exists())
            self.assertEqual((native.parent / "tuning/flags.clvr").read_text(), self.source.replace("0", "1"))
        self.assertFalse(native.exists())
        with ship.tuned_entry(self.pkg, self.entry, {}) as plain:
            self.assertEqual(plain, self.entry)
        self.assertEqual(self.tuning.read_text(), self.source)

    def test_reject_invalid_profiles(self):
        for config in (
            "[tuning.unknown]\nMODE = 1",
            "[tuning.allowed]\nMODE = [0, 1, 2]\n[tuning.wasm]\nMODE = 3",
            "[tuning.wasm]\nMODE = 4294967296",
            "[tuning.wasm]\nMODE = 0\nMODE = 1",
            '[tuning.wasm]\nWIDE = "true"',
            "[tuning.wasm]\nMODE = 1 + 1",
        ):
            with self.subTest(config=config), self.assertRaises(ValueError):
                self.profiles(config)

    def test_require_one_matching_literal(self):
        for profile in ({"UNKNOWN": 1}, {"MODE": True}, {"WIDE": 0}):
            with self.subTest(profile=profile), self.assertRaises(ValueError):
                with ship.tuned_entry(self.pkg, self.entry, profile):
                    self.fail("invalid override accepted")
        self.tuning.with_name("other.clvr").write_text(self.source)
        with self.assertRaises(ValueError):
            with ship.tuned_entry(self.pkg, self.entry, {"MODE": 1}):
                self.fail("duplicate override accepted")


class NativeTests(unittest.TestCase):
    def test_linux_size_flags_and_empty_archive(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(ship, "run") as run:
            out = Path(tmp)
            lib = out / "lib/linux-x86_64"

            def build(cmd):
                if cmd[0] == "llc":
                    (lib / "sample.o").write_bytes(bytes(256))
                if cmd[:2] == ["llvm-ar", "rcs"]:
                    (lib / "libsample.a").write_bytes(bytes(96))
                if cmd[:2] == ["llvm-ar", "t"]:
                    return subprocess.CompletedProcess(cmd, 0, stdout="sample.o\n")

            run.side_effect = build
            with self.assertRaisesRegex(RuntimeError, "full sample.o"):
                ship.build_native_target(
                    "clever", "opt", "llc", "llvm-ar", "ld.lld", out / "api.clvr",
                    "linux-x86_64", "sample", [], out, "x86-64", True,
                )
            opt, llc = [call.args[0] for call in run.call_args_list[1:3]]
            self.assertIn("-force-attribute=optsize", opt)
            for cmd in (opt, llc):
                self.assertIn("-O2", cmd)
                self.assertIn("-mcpu=x86-64", cmd)
            self.assertIn("-function-sections", llc)
