"""Run with python3 -m unittest discover -s tools/ffi."""

import ctypes
import json
import os
import sys
import xml.etree.ElementTree as ET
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

    def test_without_clever_toml(self):
        (self.pkg / "clever.toml").unlink()
        with ship.tuned_entry(self.pkg, self.entry, {"MODE": 2}) as entry:
            self.assertIn("MODE: U32 = 2", (entry.parent / "tuning/flags.clvr").read_text())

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


HEADER = """
/* bool hidden(void); */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef struct thing thing;
typedef void (*callback)(void);
_Static_assert(sizeof(int) == 4, "width");
// void also_hidden(void);
void flush(void);
bool check(const uint8_t *data, size_t len);
const struct thing* lookup(
    struct thing *self, const thing* other, void *ctx);
double calc(float x, double y);
uint64_t widths(uint8_t a, int8_t b, uint16_t c, int16_t d,
                uint32_t e, int32_t f, uint64_t g, int64_t h);
#ifdef __cplusplus
}
#endif
"""


class SignatureTests(unittest.TestCase):
    def test_prototypes(self):
        self.assertEqual(ship.extract_c_signatures(HEADER), [
            ("void", "flush", []),
            ("bool", "check", [("const uint8_t *", "data"), ("size_t", "len")]),
            ("const struct thing *", "lookup", [
                ("struct thing *", "self"), ("const thing *", "other"), ("void *", "ctx"),
            ]),
            ("double", "calc", [("float", "x"), ("double", "y")]),
            ("uint64_t", "widths", [
                ("uint8_t", "a"), ("int8_t", "b"), ("uint16_t", "c"), ("int16_t", "d"),
                ("uint32_t", "e"), ("int32_t", "f"), ("uint64_t", "g"), ("int64_t", "h"),
            ]),
        ])
        self.assertEqual(ship.extract_c_exports(HEADER + "void flush();"),
                         ["calc", "check", "flush", "lookup", "widths"])

    def test_unknown_scalar_diagnosed(self):
        with self.assertRaisesRegex(ValueError, "unsupported C ABI type"):
            ship.python_signatures(ship.extract_c_signatures("unknown result(void);"))


class ScaffoldTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.pkg = Path(temp.name)
        self.out = self.pkg / "build"
        self.target = "darwin-arm64"
        self.assets = {"static": "libsample.a", "shared": "libsample.dylib"}
        self.java = "java/src/main/java/dev/cleverlang/some_pkg"
        self.python = "python/clever_some_pkg"
        self.npm = "npm/@cleverlang-some-pkg"
        self.native = "java/src/main/resources/META-INF/native/darwin-arm64/libsample.dylib"
        (self.out / "wasm").mkdir(parents=True)
        (self.out / "wasm/some-pkg.wasm").write_bytes(b"wasm")
        for key, name in self.assets.items():
            (self.out / name).write_text(key)

    def emit(self):
        ship.emit_scaffolds("some-pkg", "sample", "1.0.0", "A & B", HEADER, "rust",
                            {self.target: self.assets}, True, self.out, self.pkg)

    def test_panama_project(self):
        self.emit()
        pom = ET.parse(self.out / "java/pom.xml")
        for field, value in [
            ("groupId", "dev.cleverlang"), ("artifactId", "clever-some-pkg"),
            ("maven.compiler.release", "22"), ("description", "A & B"),
            ("name", "Apache-2.0 WITH LLVM-exception"),
        ]:
            self.assertIn(value, [e.text for e in pom.findall(".//{*}" + field)])
        self.assertEqual((self.out / self.native).read_text(), "shared")
        loader = (self.out / self.java / "NativeLoader.java").read_text()
        for token in [*ship.TARGET_TRIPLE, "createTempFile", "getResourceAsStream",
                      "SymbolLookup.libraryLookup(path, Arena.global())"]:
            self.assertIn(token, loader)
        native = (self.out / self.java / "SomePkgNative.java").read_text()
        self.assertEqual(native.count(".downcallHandle("), 5)
        self.assertEqual(native.count(".invokeExact("), 5)
        for token in ["Linker.nativeLinker()", "FunctionDescriptor.ofVoid()",
                      "FunctionDescriptor.of(ValueLayout.JAVA_BOOLEAN, ValueLayout.ADDRESS, ValueLayout.JAVA_LONG)",
                      "public static boolean check(MemorySegment data, long len)",
                      "public static MemorySegment lookup(", "public static double calc(float x, double y)",
                      "public static long widths(byte a, byte b, short c, short d, int e, int f, long g, long h)"]:
            self.assertIn(token, native)

    def test_python_loader_and_metadata(self):
        self.emit()
        mod = self.out / self.python
        with patch("ctypes.CDLL") as load, patch("platform.machine", return_value="arm64"), \
                patch("platform.system", return_value="Darwin"):
            exec((mod / "_ffi.py").read_text(), {"__file__": str(mod / "_ffi.py")})
            lib = load.return_value
            load.assert_called_once_with(str(mod.resolve() / "lib/darwin-arm64/libsample.dylib"))
            self.assertEqual(lib.flush.argtypes, [])
            self.assertIsNone(lib.flush.restype)
            self.assertEqual(lib.check.argtypes, [ctypes.POINTER(ctypes.c_uint8), ctypes.c_size_t])
            self.assertIs(lib.check.restype, ctypes.c_bool)
            self.assertEqual(lib.lookup.argtypes, [ctypes.c_void_p] * 3)
            self.assertIs(lib.lookup.restype, ctypes.c_void_p)
            self.assertEqual(lib.calc.argtypes, [ctypes.c_float, ctypes.c_double])
            self.assertIs(lib.calc.restype, ctypes.c_double)
            self.assertIs(lib.widths.restype, ctypes.c_uint64)
        self.assertIn("from ._ffi import lib", (mod / "__init__.py").read_text())
        self.assertTrue((mod / "py.typed").exists())
        self.assertIn("lib/*/*", (mod.parent / "pyproject.toml").read_text())
        self.assertIn("graft clever_some_pkg/lib", (mod.parent / "MANIFEST.in").read_text())

    def test_legacy_extension_does_not_replace_python_loader(self):
        legacy = self.pkg / "bindings" / self.python
        legacy.mkdir(parents=True)
        (legacy / "_native.c").touch()
        (legacy / "__init__.py").write_text("from . import _native")
        self.emit()
        self.assertFalse((self.out / self.python / "_native.c").exists())
        self.assertIn("from ._ffi import lib", (self.out / self.python / "__init__.py").read_text())

    def test_overlay(self):
        wrappers = {
            "rust/src/lib.rs": "pub mod ffi;",
            "rust/src/extra.rs": "pub fn wrapper() {}",
            f"{self.python}/__init__.py": "from ._ffi import lib",
            f"{self.java}/Wrapper.java": "class Wrapper {}",
            "node/index.mjs": "node",
            "js/dist/native.mjs": "js",
            "go/extra.go": "package some_pkg",
            "swift/Sources/CleverSomePkg/Wrapper.swift": "import CSomePkg",
        }
        protected = {
            "rust/src/ffi.rs": "rust",
            "rust/lib/darwin-arm64/libsample.a": "static",
            f"{self.python}/_ffi.py": "lib.check.argtypes",
            f"{self.python}/lib/darwin-arm64/libsample.dylib": "shared",
            self.native: "shared",
            f"{self.java}/SomePkgNative.java": "downcallHandle",
            f"{self.java}/NativeLoader.java": "libraryLookup",
            "js/dist/some-pkg.wasm": "wasm",
            "go/lib/darwin-arm64/libsample.a": "static",
            "go/sample.h": HEADER,
            "swift/Sources/CSomePkg/include/sample.h": HEADER,
        }
        for relative in [*wrappers, *protected]:
            path = self.pkg / "bindings" / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(wrappers.get(relative, "corrupt"))
        self.emit()
        for relative, content in {**wrappers, **protected}.items():
            result = relative.replace("node/", self.npm + "/").replace("js/", self.npm + "/")
            self.assertIn(content, (self.out / result).read_text())
        self.assertIn("${SRCDIR}/lib/darwin-arm64", (self.out / "go/some-pkg.go").read_text())
        self.assertIn('.target(name: "CleverSomePkg"', (self.out / "swift/Package.swift").read_text())


class ShippingTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.pkg = Path(temp.name)
        self.entry = self.pkg / "src/api.clvr"
        self.entry.parent.mkdir()
        self.entry.touch()
        self.config = self.pkg / "ffi.toml"
        self.config.write_text('[ffi]\nname = "sample"\n')

    def test_discovery_order(self):
        local = self.pkg / "cleverlang/.lake/build/bin/clever"
        worktree = self.pkg / "worktrees/holiday-wrap/w1-lang-045/.lake/build/bin/clever"
        env = self.pkg / "custom"
        for path in [local, worktree, env]:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()
            path.chmod(0o755)
        with patch.object(ship, "ROOT", self.pkg / "libs"), patch.dict(os.environ, CLEVER_BIN=str(env)), \
                patch.object(ship.shutil, "which", return_value="/bin/clever"):
            self.assertEqual(Path(ship.find_clever()), env.resolve())
            del os.environ["CLEVER_BIN"]
            self.assertEqual(Path(ship.find_clever()), local)
            local.unlink()
            self.assertEqual(Path(ship.find_clever()), worktree)
            worktree.unlink()
            self.assertEqual(ship.find_clever(), "/bin/clever")

    def test_header_cli(self):
        clever = self.pkg / "clever"
        clever.write_text('#!/bin/sh\ntest "$1" = header || exit 2\necho "void example(void);"\n')
        clever.chmod(0o755)

        def cli(flag, code=0):
            res = subprocess.run([sys.executable, ship.__file__, str(self.pkg), flag],
                                 env=dict(os.environ, CLEVER_BIN=str(clever)),
                                 capture_output=True, text=True)
            self.assertEqual(res.returncode, code, res.stderr)
            return res.stderr

        cli("--sync-headers")
        header = self.pkg / "include/clv_sample.h"
        self.assertEqual(header.read_text(), "void example(void);\n")
        cli("--check-headers")
        header.write_text("changed")
        self.assertIn("header drift", cli("--check-headers", 1))
        self.assertEqual(header.read_text(), "changed")
        cli("--sync-headers")
        (header.parent / "old.h").write_text("stale")
        self.assertIn("old.h", cli("--check-headers", 1))
        self.config.write_text('[ffi]\ninclude_dir = "public"\nprefix = "test"\n')
        self.assertIn("test.h", cli("--check-headers", 1))
        cli("--sync-headers")
        cli("--check-headers")
        self.assertEqual((self.pkg / "public/test.h").read_bytes(), header.read_bytes())

    def test_wasm_routes_and_noabort(self):
        path = self.pkg / "sample.wasm"
        for mode, direct, expected in [
            ("direct", True, "direct"), ("llvm", False, "llvm"), ("both", True, "direct")
        ]:
            with self.subTest(mode=mode), patch.object(ship, "run") as run:
                def compile_wasm(cmd, check):
                    path.write_bytes(b"wasm")
                    return subprocess.CompletedProcess(cmd, 0)
                run.side_effect = compile_wasm
                self.assertEqual(ship.build_wasm("clever", self.entry, path, mode, False), expected)
                run.assert_called_once()
                cmd = run.call_args.args[0]
                self.assertEqual("--direct" in cmd, direct)
                self.assertNotIn("--require-noabort", cmd)

    @patch.object(ship, "find_clever", return_value="clever")
    @patch.object(ship, "find_tool", side_effect=lambda name, dirs: name if name != "wasm-opt" else None)
    @patch.object(ship, "run")
    def test_require_noabort_and_fallback(self, run, _tool, _clever):
        self.config.write_text('[ffi]\nname = "sample"\nrequire_noabort = true\nwasm_mode = "both"\n')

        def build(cmd, check=True):
            if cmd[1] == "header":
                return subprocess.CompletedProcess(cmd, 0, stdout="void flush(void);")
            if cmd[1] == "rust":
                return subprocess.CompletedProcess(cmd, 0, stdout="rust")
            if cmd[0] == "llc":
                Path(cmd[-1]).write_bytes(b"obj")
            if cmd[:2] == ["llvm-ar", "rcs"]:
                Path(cmd[2]).write_bytes(b"archive")
            if cmd[:2] == ["llvm-ar", "t"]:
                return subprocess.CompletedProcess(cmd, 0, stdout="clv_sample.o\n")
            if cmd[0] == "ld.lld":
                Path(cmd[-1]).write_bytes(b"shared")
            if cmd[1] == "wasm":
                path = Path(cmd[-1])
                if "--direct" in cmd:
                    path.write_bytes(b"partial")
                    return subprocess.CompletedProcess(cmd, 1, stderr="unsupported")
                self.assertFalse(path.exists())
                path.write_bytes(b"wasm")
            return subprocess.CompletedProcess(cmd, 0)

        run.side_effect = build
        ship.ship_package(str(self.pkg), ["linux-arm64"], self.pkg / "out", "x86-64", False)
        cmds = [call.args[0] for call in run.call_args_list if call.args[0][1] in ("c", "wasm")]
        self.assertEqual([cmd[1] for cmd in cmds], ["c", "wasm", "wasm"])
        self.assertIn("--llvm", cmds[0])
        self.assertIn("--direct", cmds[1])
        self.assertNotIn("--direct", cmds[2])
        for cmd in cmds:
            self.assertIn("--require-noabort", cmd)
        manifest = json.loads((self.pkg / "out/sample/manifest.json").read_text())
        self.assertEqual(manifest["wasm_backend"], "llvm")
        self.assertTrue(manifest["require_noabort"])
