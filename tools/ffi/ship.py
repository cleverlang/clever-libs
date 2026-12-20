#!/usr/bin/env python3
"""
clever-libs unified FFI & multi-platform packaging pipeline.

Builds zero-C native static (.a) and shared (.dylib/.so) libraries via direct
CleverLang LLVM IR (--llvm --release), emits C/Rust declarations via
`clever header` / `clever rust`, optionally emits Wasm (--direct), and
generates ready-to-publish package scaffolds for:
  - C / C++ / Zig   (header + .a/.dylib/.so + pkg-config .pc)
  - Rust            (crate with build.rs + clever rust ffi.rs)
  - Python          (pyproject.toml + ctypes loader over bundled lib)
  - JS / TS         (@cleverlang/<pkg> with conditional exports: native + wasm)
  - Go              (go.mod + cgo bridge)
  - Swift           (Package.swift + module.modulemap)

Usage:
  python3 tools/ffi/ship.py crypto/pq
  python3 tools/ffi/ship.py crypto/pq --targets darwin-arm64,linux-x86_64
  python3 tools/ffi/ship.py --all --targets darwin-arm64
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from contextlib import contextmanager
from pathlib import Path
from typing import Dict, Iterator, List, Union

ROOT = Path(__file__).resolve().parents[2]
MACOS_MIN = "13.0"

TARGET_TRIPLE = {
    "darwin-arm64": f"arm64-apple-macos{MACOS_MIN}",
    "linux-x86_64": "x86_64-unknown-linux-gnu",
    "linux-arm64": "aarch64-unknown-linux-gnu",
}

DEFAULT_X86_CPU = "x86-64-v3"
Profile = Dict[str, Union[bool, int]]

NPM_OS_ARCH = {
    "darwin-arm64": ("darwin", "arm64", "darwin-arm64"),
    "linux-x86_64": ("linux", "x64", "linux-x64-gnu"),
    "linux-arm64": ("linux", "arm64", "linux-arm64-gnu"),
}


def find_tool(name: str, extra_dirs: List[str] | None = None) -> str | None:
    found = shutil.which(name)
    if found:
        return found
    for d in extra_dirs or []:
        p = Path(d) / name
        if p.is_file() and os.access(p, os.X_OK):
            return str(p)
    return None


def find_clever() -> str:
    env = os.environ.get("CLEVER_BIN")
    if env and Path(env).is_file():
        return env
    candidates = [
        str(ROOT.parent / "cleverlang/.lake/build/bin/clever"),
    ]
    for c in candidates:
        if Path(c).is_file():
            return c
    found = shutil.which("clever")
    if found:
        return found
    raise SystemExit("error: could not locate `clever` binary (set CLEVER_BIN)")


def parse_simple_toml(path: Path) -> Dict[str, object]:
    """Minimal TOML reader (works on Python 3.9+ with no external deps)."""
    data: Dict[str, object] = {}
    section = data
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        if line.startswith("[") and line.endswith("]"):
            key = line[1:-1].strip()
            section = data.setdefault(key, {})  # type: ignore[assignment]
            continue
        if "=" not in line:
            raise ValueError(f"{path}: expected key = value, got {line!r}")
        k, v = [p.strip() for p in line.split("=", 1)]
        if k in section:
            raise ValueError(f"{path}: duplicate key {k}")
        if v.startswith("[") and v.endswith("]"):
            inner = v[1:-1].strip()
            items = [x.strip().strip('"').strip("'") for x in inner.split(",") if x.strip()]
            section[k] = items  # type: ignore[index]
        elif v.startswith('"') and v.endswith('"'):
            section[k] = v[1:-1]  # type: ignore[index]
        elif v.startswith("'") and v.endswith("'"):
            section[k] = v[1:-1]  # type: ignore[index]
        elif v in ("true", "false"):
            section[k] = v == "true"  # type: ignore[index]
        elif re.fullmatch(r"0|[1-9][0-9]*", v):
            section[k] = int(v)
        else:
            section[k] = v  # type: ignore[index]
    return data


def tuning_profiles(cfg: Dict[str, object]) -> Dict[str, Profile]:
    """Read literal overrides, optionally restricted by [tuning.allowed]."""
    profiles = {}
    allowed = cfg.get("tuning.allowed", {})
    if not isinstance(allowed, dict):
        raise ValueError("expected a [tuning.allowed] table")
    for section, settings in cfg.items():
        if not section.startswith("tuning.") or section == "tuning.allowed":
            continue
        target = section.removeprefix("tuning.")
        if target not in (*TARGET_TRIPLE, "wasm") or not isinstance(settings, dict):
            raise ValueError(f"unknown tuning target [{section}]")
        profile = {}
        for name, value in settings.items():
            if not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", name):
                raise ValueError(f"invalid tuning constant {name!r}")
            if type(value) not in (bool, int) or not 0 <= value <= 0xffffffff:
                raise ValueError(f"{name}: expected a Bool or U32 literal")
            literal = str(value).lower()
            if name in allowed and (not isinstance(allowed[name], list) or literal not in allowed[name]):
                raise ValueError(f"{name}: expected one of {allowed[name]}, got {literal}")
            profile[name] = value
        profiles[target] = profile
    return profiles


@contextmanager
def tuned_entry(pkg_dir: Path, entry: Path, profile: Profile) -> Iterator[Path]:
    """Compile each configured target from a fresh copy of the package source."""
    if not profile:
        yield entry
        return
    relative = entry.resolve().relative_to((pkg_dir / "src").resolve())
    with tempfile.TemporaryDirectory(prefix="clever-ffi-") as tmp:
        root = Path(tmp)
        shutil.copy2(pkg_dir / "clever.toml", root)
        src = root / "src"
        shutil.copytree(pkg_dir / "src", src)
        files = {p: p.read_text(encoding="utf-8") for p in (src / "tuning").glob("*.clvr")}
        for name, value in profile.items():
            kind, literal = ("Bool", r"true|false") if isinstance(value, bool) else ("U32", r"[0-9]+")
            pattern = re.compile(
                rf"^([ \t]*const[ \t]+{re.escape(name)}[ \t]*:[ \t]*{kind}[ \t]*=[ \t]*)"
                rf"(?:{literal})(?=[ \t]*(?://.*)?$)", re.MULTILINE
            )
            count = 0
            for path, source in files.items():
                files[path], n = pattern.subn(r"\g<1>" + str(value).lower(), source)
                count += n
            if count != 1:
                raise ValueError(f"expected one literal {kind} definition of {name} in src/tuning, found {count}")
        for path, source in files.items():
            path.write_text(source, encoding="utf-8")
        yield src / relative


def run(cmd: List[str], cwd: Path | None = None, check: bool = True) -> subprocess.CompletedProcess[str]:
    res = subprocess.run(cmd, cwd=str(cwd) if cwd else None, capture_output=True, text=True)
    if check and res.returncode != 0:
        raise RuntimeError(
            f"command failed ({res.returncode}): {' '.join(cmd)}\n"
            f"stdout:\n{res.stdout}\nstderr:\n{res.stderr}"
        )
    return res


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def extract_c_exports(header_text: str) -> List[str]:
    """Extract exported C function names from `clever header` output."""
    syms: List[str] = []
    for line in header_text.splitlines():
        s = line.strip()
        if not s or s.startswith("/*") or s.startswith("*") or s.startswith("#") or s.startswith("typedef") or s.startswith("struct") or s.startswith("_Static_assert") or s.startswith("}") or s.startswith("extern "):
            continue
        m = re.match(r"^[A-Za-z_][A-Za-z0-9_*\s]+\s+\*?([A-Za-z_][A-Za-z0-9_]*)\s*\(", s)
        if m and m.group(1) not in ("if", "for", "while"):
            syms.append(m.group(1))
    return sorted(set(syms))


def build_native_target(
    clever: str,
    opt_bin: str,
    llc_bin: str,
    ar_bin: str,
    ld_lld: str | None,
    entry: Path,
    target: str,
    libname: str,
    exports: List[str],
    out_dir: Path,
    x86_cpu: str,
    size: bool,
) -> Dict[str, str]:
    tdir = out_dir / "lib" / target
    tdir.mkdir(parents=True, exist_ok=True)
    ll = tdir / f"{libname}.ll"
    bc = tdir / f"{libname}.bc"
    obj = tdir / f"{libname}.o"
    stat = tdir / f"lib{libname}.a"
    artifacts: Dict[str, str] = {}

    run([clever, "c", str(entry), "--llvm", "--platform", target, "--release", "-o", str(ll)])
    # LLVM 23 uses function attributes for size optimization.
    level = "-O2" if size else "-O3"
    cpu = [f"-mcpu={x86_cpu}"] if target == "linux-x86_64" else []
    attrs = ["-force-attribute=optsize"] if size else []
    run([opt_bin, level, *attrs, *cpu, str(ll), "-o", str(bc)])
    llc_cmd = [llc_bin, level, *cpu, f"-mtriple={TARGET_TRIPLE[target]}", "-relocation-model=pic", "-filetype=obj"]
    if target.startswith("linux-"):
        llc_cmd += ["-function-sections", "-data-sections"]
    llc_cmd += [str(bc), "-o", str(obj)]
    run(llc_cmd)
    if stat.exists():
        stat.unlink()
    run([ar_bin, "rcs", str(stat), str(obj)])
    members = run([ar_bin, "t", str(stat)]).stdout.splitlines()
    if members != [obj.name] or stat.stat().st_size <= obj.stat().st_size:
        raise RuntimeError(f"{stat} does not contain the full {obj.name} object")
    artifacts["static"] = str(stat.relative_to(out_dir))

    if target == "darwin-arm64" and sys.platform == "darwin":
        sdk = run(["xcrun", "--show-sdk-path"]).stdout.strip()
        dylib = tdir / f"lib{libname}.dylib"
        exp_list = tdir / "exports.sym"
        exp_list.write_text("".join(f"_{s}\n" for s in exports), encoding="utf-8")
        cmd = [
            "ld", "-dylib", "-dead_strip", "-arch", "arm64",
            "-platform_version", "macos", MACOS_MIN, MACOS_MIN,
            "-syslibroot", sdk, "-lSystem",
            "-install_name", f"@rpath/lib{libname}.dylib",
        ]
        if exports:
            cmd += ["-exported_symbols_list", str(exp_list)]
        cmd += [str(obj), "-o", str(dylib)]
        run(cmd)
        artifacts["shared"] = str(dylib.relative_to(out_dir))
    elif target.startswith("linux-") and ld_lld:
        so = tdir / f"lib{libname}.so"
        vscript = tdir / "exports.map"
        if exports:
            body = "; ".join(exports)
            vscript.write_text(f"{{\n  global: {body};\n  local: *;\n}};\n", encoding="utf-8")
        cmd = [ld_lld, "-shared", "--gc-sections", "-soname", f"lib{libname}.so"]
        if exports:
            cmd += ["--version-script", str(vscript)]
        cmd += [str(obj), "-o", str(so)]
        run(cmd)
        artifacts["shared"] = str(so.relative_to(out_dir))

    # Keep dist clean of bulky intermediate IR unless requested via KEEP_IR=1
    if os.environ.get("KEEP_IR") != "1":
        ll.unlink(missing_ok=True)
        bc.unlink(missing_ok=True)
        obj.unlink(missing_ok=True)
    return artifacts


def emit_scaffolds(
    pkg_name: str,
    libname: str,
    version: str,
    description: str,
    header_text: str,
    rust_text: str,
    built_targets: Dict[str, Dict[str, str]],
    has_wasm: bool,
    out_dir: Path,
) -> None:
    repo_url = "https://github.com/cleverlang/clever-libs"
    # 1. C / C++ / Zig
    cdir = out_dir / "c"
    cdir.mkdir(parents=True, exist_ok=True)
    (cdir / f"{libname}.h").write_text(header_text, encoding="utf-8")
    (cdir / f"{libname}.pc").write_text(
        f"prefix=/usr/local\n"
        f"libdir=${{prefix}}/lib\n"
        f"includedir=${{prefix}}/include\n\n"
        f"Name: {libname}\n"
        f"Description: {description}\n"
        f"Version: {version}\n"
        f"Libs: -L${{libdir}} -l{libname}\n"
        f"Cflags: -I${{includedir}}\n",
        encoding="utf-8",
    )

    # 2. Rust crate
    rdir = out_dir / "rust"
    (rdir / "src").mkdir(parents=True, exist_ok=True)
    (rdir / "Cargo.toml").write_text(
        f'[package]\nname = "clever-{pkg_name}"\nversion = "{version}"\nedition = "2021"\n'
        f'license = "Apache-2.0 WITH LLVM-exception"\ndescription = "{description}"\n'
        f'repository = "{repo_url}"\n\n[build-dependencies]\n',
        encoding="utf-8",
    )
    (rdir / "build.rs").write_text(
        'fn main() {\n'
        f'    let os = std::env::var("CARGO_CFG_TARGET_OS").unwrap_or_default();\n'
        f'    let arch = std::env::var("CARGO_CFG_TARGET_ARCH").unwrap_or_default();\n'
        '    let triple = match (os.as_str(), arch.as_str()) {\n'
        '        ("macos", "aarch64") => "darwin-arm64",\n'
        '        ("linux", "x86_64") => "linux-x86_64",\n'
        '        ("linux", "aarch64") => "linux-arm64",\n'
        '        _ => panic!("unsupported target {os}-{arch}"),\n'
        '    };\n'
        '    let dir = std::path::PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("lib").join(triple);\n'
        '    println!("cargo:rustc-link-search=native={}", dir.display());\n'
        f'    println!("cargo:rustc-link-lib=static={libname}");\n'
        '}\n',
        encoding="utf-8",
    )
    (rdir / "src" / "ffi.rs").write_text(rust_text, encoding="utf-8")
    (rdir / "src" / "lib.rs").write_text(
        "//! Pure-CleverLang library compiled directly via LLVM IR (0 C).\n"
        "pub mod ffi;\n",
        encoding="utf-8",
    )
    for t, arts in built_targets.items():
        if "static" in arts:
            dst = rdir / "lib" / t
            dst.mkdir(parents=True, exist_ok=True)
            shutil.copy2(out_dir / arts["static"], dst / f"lib{libname}.a")

    # 3. Python package (zero-build ctypes loader)
    pdir = out_dir / "python"
    py_mod = f"clever_{pkg_name.replace('-', '_')}"
    (pdir / py_mod / "lib").mkdir(parents=True, exist_ok=True)
    (pdir / "pyproject.toml").write_text(
        f'[project]\nname = "clever-{pkg_name}"\nversion = "{version}"\n'
        f'description = "{description}"\nlicense = {{ text = "Apache-2.0 WITH LLVM-exception" }}\n'
        f'requires-python = ">=3.9"\n\n[build-system]\nrequires = ["setuptools>=61"]\n'
        f'build-backend = "setuptools.build_meta"\n\n'
        f'[tool.setuptools.package-data]\n{py_mod} = ["lib/*"]\n',
        encoding="utf-8",
    )
    (pdir / py_mod / "__init__.py").write_text(
        f'"""Python bindings for clever-{pkg_name} (zero-C CleverLang LLVM build)."""\n'
        "import ctypes, platform, pathlib\n\n"
        "def _load_lib() -> ctypes.CDLL:\n"
        '    sysname = platform.system().lower()\n'
        '    mach = platform.machine().lower()\n'
        '    if sysname == "darwin" and mach in ("arm64", "aarch64"):\n'
        f'        rel = "lib/darwin-arm64/lib{libname}.dylib"\n'
        '    elif sysname == "linux" and mach in ("x86_64", "amd64"):\n'
        f'        rel = "lib/linux-x86_64/lib{libname}.so"\n'
        '    elif sysname == "linux" and mach in ("arm64", "aarch64"):\n'
        f'        rel = "lib/linux-arm64/lib{libname}.so"\n'
        '    else:\n'
        '        raise OSError(f"unsupported platform: {sysname}-{mach}")\n'
        "    return ctypes.CDLL(str(pathlib.Path(__file__).resolve().parent / rel))\n\n"
        "lib = _load_lib()\n",
        encoding="utf-8",
    )
    for t, arts in built_targets.items():
        if "shared" in arts:
            dst = pdir / py_mod / "lib" / t
            dst.mkdir(parents=True, exist_ok=True)
            src = out_dir / arts["shared"]
            shutil.copy2(src, dst / src.name)

    # 4. npm (@cleverlang/<pkg>) — dual native + wasm conditional exports
    ndir = out_dir / "npm" / f"@cleverlang-{pkg_name}"
    (ndir / "dist").mkdir(parents=True, exist_ok=True)
    opt_deps: Dict[str, str] = {}
    for t, arts in built_targets.items():
        if "shared" not in arts or t not in NPM_OS_ARCH:
            continue
        os_name, cpu, suffix = NPM_OS_ARCH[t]
        p_pkg = f"@cleverlang/{pkg_name}-{suffix}"
        opt_deps[p_pkg] = version
        p_dir = out_dir / "npm" / f"@cleverlang-{pkg_name}-{suffix}"
        p_dir.mkdir(parents=True, exist_ok=True)
        src = out_dir / arts["shared"]
        shutil.copy2(src, p_dir / src.name)
        (p_dir / "package.json").write_text(
            json.dumps(
                {
                    "name": p_pkg,
                    "version": version,
                    "os": [os_name],
                    "cpu": [cpu],
                    "main": src.name,
                    "license": "Apache-2.0 WITH LLVM-exception",
                    "repository": {"type": "git", "url": repo_url},
                },
                indent=2,
            ) + "\n",
            encoding="utf-8",
        )
    exports_map: Dict[str, object] = {
        "./native": "./dist/native.mjs",
    }
    root_cond: Dict[str, str] = {
        "types": "./dist/index.d.ts",
        "node": "./dist/native.mjs",
        "bun": "./dist/native.mjs",
        "deno": "./dist/native.mjs",
    }
    if has_wasm:
        shutil.copy2(out_dir / "wasm" / f"{pkg_name}.wasm", ndir / "dist" / f"{pkg_name}.wasm")
        exports_map["./wasm"] = "./dist/wasm.mjs"
        root_cond = {
            "types": "./dist/index.d.ts",
            "browser": "./dist/wasm.mjs",
            "workerd": "./dist/wasm.mjs",
            "edge-light": "./dist/wasm.mjs",
            "node": "./dist/native.mjs",
            "bun": "./dist/native.mjs",
            "deno": "./dist/native.mjs",
            "default": "./dist/wasm.mjs",
        }
    exports_map["."] = root_cond
    (ndir / "package.json").write_text(
        json.dumps(
            {
                "name": f"@cleverlang/{pkg_name}",
                "version": version,
                "description": description,
                "type": "module",
                "license": "Apache-2.0 WITH LLVM-exception",
                "repository": {"type": "git", "url": repo_url},
                "exports": exports_map,
                "optionalDependencies": opt_deps,
            },
            indent=2,
        ) + "\n",
        encoding="utf-8",
    )
    (ndir / "dist" / "native.mjs").write_text(
        f'import {{ createRequire }} from "node:module";\n'
        f'const require = createRequire(import.meta.url);\n'
        f'const key = `${{process.platform}}-${{process.arch}}`;\n'
        f'const map = {{\n'
        f'  "darwin-arm64": "@cleverlang/{pkg_name}-darwin-arm64/lib{libname}.dylib",\n'
        f'  "linux-x64": "@cleverlang/{pkg_name}-linux-x64-gnu/lib{libname}.so",\n'
        f'  "linux-arm64": "@cleverlang/{pkg_name}-linux-arm64-gnu/lib{libname}.so",\n'
        f'}};\n'
        f'export const libraryPath = map[key] ? require.resolve(map[key]) : null;\n'
        f'if (!libraryPath) throw new Error(`Unsupported platform for @cleverlang/{pkg_name}: ${{key}}`);\n',
        encoding="utf-8",
    )
    if has_wasm:
        (ndir / "dist" / "wasm.mjs").write_text(
            f'export const wasmUrl = new URL("./{pkg_name}.wasm", import.meta.url);\n'
            f'export async function loadWasm(imports = {{}}) {{\n'
            f'  const bytes = await (await fetch(wasmUrl)).arrayBuffer();\n'
            f'  return WebAssembly.instantiate(bytes, imports);\n'
            f'}}\n',
            encoding="utf-8",
        )
    (ndir / "dist" / "index.d.ts").write_text(
        f"export declare const libraryPath: string | null;\n"
        + (f"export declare const wasmUrl: URL;\nexport declare function loadWasm(imports?: WebAssembly.Imports): Promise<WebAssembly.WebAssemblyInstantiatedSource>;\n" if has_wasm else ""),
        encoding="utf-8",
    )

    # 5. Go (cgo)
    gdir = out_dir / "go"
    gdir.mkdir(parents=True, exist_ok=True)
    (gdir / "go.mod").write_text(f"module github.com/cleverlang/clever-libs/go/{pkg_name}\n\ngo 1.22\n", encoding="utf-8")
    shutil.copy2(cdir / f"{libname}.h", gdir / f"{libname}.h")
    (gdir / f"{pkg_name}.go").write_text(
        f'package {pkg_name.replace("-", "_")}\n\n'
        f'/*\n#cgo CFLAGS: -I${{SRCDIR}}\n'
        f'#cgo darwin,arm64 LDFLAGS: -L${{SRCDIR}}/../lib/darwin-arm64 -l{libname}\n'
        f'#cgo linux,amd64 LDFLAGS: -L${{SRCDIR}}/../lib/linux-x86_64 -l{libname}\n'
        f'#cgo linux,arm64 LDFLAGS: -L${{SRCDIR}}/../lib/linux-arm64 -l{libname}\n'
        f'#include "{libname}.h"\n*/\nimport "C"\n',
        encoding="utf-8",
    )

    # 6. Swift (modulemap + Package.swift)
    sdir = out_dir / "swift"
    (sdir / "Sources" / f"C{pkg_name.capitalize()}" / "include").mkdir(parents=True, exist_ok=True)
    shutil.copy2(cdir / f"{libname}.h", sdir / "Sources" / f"C{pkg_name.capitalize()}" / "include" / f"{libname}.h")
    (sdir / "Sources" / f"C{pkg_name.capitalize()}" / "include" / "module.modulemap").write_text(
        f"module C{pkg_name.capitalize()} {{\n"
        f'    header "{libname}.h"\n'
        f'    link "{libname}"\n'
        f"    export *\n"
        f"}}\n",
        encoding="utf-8",
    )
    (sdir / "Package.swift").write_text(
        f'// swift-tools-version: 5.9\nimport PackageDescription\n\n'
        f'let package = Package(\n'
        f'    name: "Clever{pkg_name.capitalize()}",\n'
        f'    platforms: [.macOS(.v13), .iOS(.v16)],\n'
        f'    products: [.library(name: "Clever{pkg_name.capitalize()}", targets: ["C{pkg_name.capitalize()}"])],\n'
        f'    targets: [.systemLibrary(name: "C{pkg_name.capitalize()}")]\n'
        f')\n',
        encoding="utf-8",
    )


def ship_package(pkg_rel: str, targets: List[str], out_root: Path, x86_cpu: str, size: bool) -> None:
    pkg_dir = ROOT / pkg_rel
    cfg_path = pkg_dir / "ffi.toml"
    if not cfg_path.is_file():
        raise SystemExit(f"error: missing {cfg_path}")
    cfg = parse_simple_toml(cfg_path)
    profiles = tuning_profiles(cfg)
    ffi = cfg.get("ffi", {})
    if not isinstance(ffi, dict):
        raise SystemExit(f"error: invalid [ffi] section in {cfg_path}")
    pkg_name = str(ffi.get("name") or pkg_dir.name)
    libname = str(ffi.get("prefix") or f"clv_{pkg_name.replace('-', '_')}")
    version = str(ffi.get("version") or "0.4.0")
    description = str(ffi.get("description") or f"Pure-CleverLang {pkg_name} library (zero C)")
    entry = pkg_dir / str(ffi.get("entry") or "src/api.clvr")
    if not entry.is_file():
        raise SystemExit(f"error: missing entry {entry}")

    clever = find_clever()
    llvm_dirs = ["/opt/homebrew/opt/llvm/bin", "/usr/local/opt/llvm/bin"]
    opt_bin = find_tool("opt", llvm_dirs)
    llc_bin = find_tool("llc", llvm_dirs)
    ar_bin = find_tool("llvm-ar", llvm_dirs)
    ld_lld = find_tool("ld.lld", ["/opt/homebrew/bin", "/usr/local/bin"] + llvm_dirs)
    if not opt_bin or not llc_bin or not ar_bin:
        raise SystemExit("error: need `opt`, `llc`, and `llvm-ar` on PATH (or /opt/homebrew/opt/llvm/bin)")

    out_dir = out_root / pkg_name
    if out_dir.exists():
        shutil.rmtree(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    print(f"=== Shipping {pkg_rel} ({libname} v{version}) ===")
    header_text = run([clever, "header", str(entry)]).stdout
    rust_text = run([clever, "rust", str(entry)]).stdout
    exports = extract_c_exports(header_text)
    print(f"  exports: {len(exports)} symbols")

    built_targets: Dict[str, Dict[str, str]] = {}
    for target in targets:
        if target not in TARGET_TRIPLE:
            raise SystemExit(f"error: unknown target {target}")
        print(f"  building {target}...")
        with tuned_entry(pkg_dir, entry, profiles.get(target, {})) as source:
            built_targets[target] = build_native_target(
                clever, opt_bin, llc_bin, ar_bin, ld_lld, source, target, libname, exports, out_dir, x86_cpu, size
            )

    has_wasm = False
    if ffi.get("wasm", True):
        wdir = out_dir / "wasm"
        wdir.mkdir(parents=True, exist_ok=True)
        wpath = wdir / f"{pkg_name}.wasm"
        with tuned_entry(pkg_dir, entry, profiles.get("wasm", {})) as source:
            wres = run([clever, "wasm", str(source), "--direct", "-o", str(wpath)], check=False)
        if wres.returncode == 0 and wpath.is_file() and wpath.stat().st_size > 0:
            wasm_opt = find_tool("wasm-opt", ["/opt/homebrew/bin", "/usr/local/bin"])
            if wasm_opt:
                wopt = wdir / f"{pkg_name}.opt.wasm"
                ores = run([wasm_opt, "-O3", "--all-features", str(wpath), "-o", str(wopt)], check=False)
                if ores.returncode == 0 and wopt.is_file() and wopt.stat().st_size > 0:
                    wopt.replace(wpath)
            has_wasm = True
            print(f"  wasm: {wpath.stat().st_size} bytes")
        else:
            shutil.rmtree(wdir, ignore_errors=True)
            print("  wasm: skipped (--direct did not succeed)")

    emit_scaffolds(pkg_name, libname, version, description, header_text, rust_text, built_targets, has_wasm, out_dir)

    checksums: Dict[str, str] = {}
    for t, arts in built_targets.items():
        for kind, rel in arts.items():
            checksums[rel] = sha256_file(out_dir / rel)
    if has_wasm:
        rel = f"wasm/{pkg_name}.wasm"
        checksums[rel] = sha256_file(out_dir / rel)

    manifest = {
        "package": pkg_name,
        "lib": libname,
        "version": version,
        "source": pkg_rel,
        "exports": len(exports),
        "targets": built_targets,
        "optimization": "size" if size else "speed",
        "tuning": {t: p for t, p in profiles.items() if t in built_targets or (t == "wasm" and has_wasm)},
        "wasm": has_wasm,
        "sha256": checksums,
    }
    if "linux-x86_64" in targets:
        manifest["x86_cpu"] = x86_cpu
    (out_dir / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    print(f"  done -> {out_dir}")


def main() -> None:
    ap = argparse.ArgumentParser(description="Build multi-platform zero-C FFI packages for clever-libs")
    ap.add_argument("package", nargs="?", help="Relative package path, e.g. crypto/pq")
    ap.add_argument("--all", action="store_true", help="Ship every package containing ffi.toml")
    ap.add_argument("--targets", default="darwin-arm64,linux-x86_64,linux-arm64")
    ap.add_argument(
        "--x86-cpu", default=DEFAULT_X86_CPU, choices=["x86-64", "x86-64-v2", "x86-64-v3", "x86-64-v4"],
        help="minimum Linux x86-64 CPU level (default: %(default)s)",
    )
    ap.add_argument("--size", action="store_true", help="optimize native code for size with LLVM O2 + optsize")
    ap.add_argument("--out", default=str(ROOT / "dist"))
    args = ap.parse_args()

    targets = [t.strip() for t in args.targets.split(",") if t.strip()]
    out_root = Path(args.out).resolve()
    if args.all:
        pkgs = sorted(str(p.parent.relative_to(ROOT)) for p in ROOT.glob("*/*/ffi.toml"))
        if not pkgs:
            raise SystemExit("no packages with ffi.toml found")
        for p in pkgs:
            ship_package(p, targets, out_root, args.x86_cpu, args.size)
    elif args.package:
        ship_package(args.package.rstrip("/"), targets, out_root, args.x86_cpu, args.size)
    else:
        ap.error("provide a package path or --all")


if __name__ == "__main__":
    try:
        main()
    except ValueError as exc:
        raise SystemExit(f"error: {exc}") from exc
