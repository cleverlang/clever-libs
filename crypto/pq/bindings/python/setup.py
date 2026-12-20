"""Builds clever_pq._native from the clever-pq C amalgamation with the system C compiler.

Environment:
  CLEVER_PQ_C       C source(s) (os.pathsep-separated). Default: ../../dist/clever_pq.c
  CLEVER_PQ_H       matching header(s), scanned to detect which algorithm families are exported.
                    Default: each source with a .h extension.
  CLEVER_PQ_NATIVE  "1" adds -mcpu=native (arm64) / -march=native (others).
"""

import glob
import os
import platform
import shutil
import sys

from setuptools import Extension, setup

HERE = os.path.dirname(os.path.abspath(__file__))
VENDOR = os.path.join(HERE, "vendor")

FAMILIES = {
    # family: (macro, every symbol the binding calls)
    "slh_dsa": (
        "CPQ_HAVE_SLHDSA",
        [
            f"pq_slhdsa_{h}_{s}_{op}"
            for h in ("sha2", "shake")
            for s in ("128s", "128f", "192s", "192f", "256s", "256f")
            for op in ("keygen_internal", "sign_internal", "sign", "sign_hardened", "sign_prehash",
                       "verify_internal", "verify", "verify_prehash")
        ],
    ),
    "ml_kem": (
        "CPQ_HAVE_MLKEM",
        [f"pq_mlkem{k}_{op}" for k in ("768", "1024")
         for op in ("keygen_internal", "encaps_internal", "decaps", "check_ek", "check_dk")],
    ),
    "ml_dsa": (
        "CPQ_HAVE_MLDSA",
        [f"pq_mldsa{k}_{op}" for k in ("44", "65", "87")
         for op in ("keygen_internal", "sign_internal", "sign", "sign_mu", "verify_internal",
                    "verify", "verify_mu")],
    ),
}


def env_paths(name):
    value = os.environ.get(name, "")
    return [os.path.normpath(os.path.abspath(p)) for p in value.split(os.pathsep) if p] or None


def resolve_inputs():
    """(sources, headers): CLEVER_PQ_C/H, else <repo>/dist, else a previously vendored copy
    (an sdist built from the repo carries one in vendor/)."""
    sources, headers = env_paths("CLEVER_PQ_C"), env_paths("CLEVER_PQ_H")
    if sources is None:
        default = os.path.normpath(os.path.join(HERE, "..", "..", "dist", "clever_pq.c"))
        vendored = sorted(glob.glob(os.path.join(VENDOR, "*.c")))
        if os.path.isfile(default) or not vendored:
            sources = [default]
        else:
            sources = vendored
            headers = headers or sorted(glob.glob(os.path.join(VENDOR, "*.h")))
    headers = headers or [os.path.splitext(c)[0] + ".h" for c in sources]
    for path in sources + headers:
        if not os.path.isfile(path):
            sys.exit(f"clever-pq: {path} does not exist. Point CLEVER_PQ_C / CLEVER_PQ_H at the "
                     "clever-pq C amalgamation and its header "
                     "(default: <repo>/dist/clever_pq.{c,h}).")
    return sources, headers


def vendor(sources, headers):
    """setuptools only accepts relative source paths, so copy the inputs into vendor/."""
    if all(os.path.dirname(p) == VENDOR for p in sources + headers):
        return [os.path.relpath(p, HERE) for p in sources]
    os.makedirs(VENDOR, exist_ok=True)
    for stale in glob.glob(os.path.join(VENDOR, "*.[ch]")):
        os.remove(stale)
    for i, h in enumerate(headers):
        shutil.copyfile(h, os.path.join(VENDOR, f"{i}_{os.path.basename(h)}"))
    rel = []
    for i, c in enumerate(sources):
        rel.append(os.path.join("vendor", f"{i}_{os.path.basename(c)}"))
        shutil.copyfile(c, os.path.join(HERE, rel[-1]))
    return rel


sources, headers = resolve_inputs()
exported = "".join(open(h, encoding="utf-8").read() for h in headers)
macros, found = [], []
for family, (macro, symbols) in FAMILIES.items():
    present = [s for s in symbols if s + "(" in exported]
    if len(present) == len(symbols):
        macros.append((macro, "1"))
        found.append(family)
    elif present:
        sys.exit(f"clever-pq: {headers} export only {len(present)}/{len(symbols)} {family} symbols")
if not found:
    sys.exit(f"clever-pq: {headers} export no ML-KEM, ML-DSA or SLH-DSA functions")
print(f"clever-pq: building {', '.join(found)} from {', '.join(sources)}")
inputs = [(p, os.path.getsize(p), os.path.getmtime(p)) for p in sources + headers]
sources = vendor(sources, headers)

core_flags = ["-O3", "-w", "-DNDEBUG"]
if os.environ.get("CLEVER_PQ_NATIVE", "").lower() in ("1", "true", "yes"):
    core_flags.append("-mcpu=native" if platform.machine().lower() in ("arm64", "aarch64")
                      else "-march=native")

# setuptools reuses objects in build/ by timestamp only; it does not notice a different
# CLEVER_PQ_C, family macros or flags. Start from a clean build/ whenever those change.
stamp_dir = os.path.join(HERE, "build")
stamp_path = os.path.join(stamp_dir, ".clever_pq_config")
stamp = repr((inputs, macros, core_flags))
try:
    with open(stamp_path, encoding="utf-8") as f:
        stale = f.read() != stamp
except OSError:
    stale = True
if stale:
    shutil.rmtree(stamp_dir, ignore_errors=True)
    os.makedirs(stamp_dir)
    with open(stamp_path, "w", encoding="utf-8") as f:
        f.write(stamp)

setup(
    # The generated C is compiled as its own static library so it gets -O3 -w while the
    # hand-written extension keeps normal warnings.
    libraries=[("clever_pq_core", {"sources": sources, "cflags": core_flags})],
    ext_modules=[
        Extension(
            "clever_pq._native",
            sources=["clever_pq/_native.c"],
            define_macros=macros,
            extra_compile_args=["-O2"],
        )
    ],
)
