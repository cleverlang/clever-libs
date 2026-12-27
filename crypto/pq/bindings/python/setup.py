"""Builds clever_pq._native, a CPython extension over the clever-pq static library.

The cryptography is libclv_pq.a, compiled straight from LLVM IR by crypto/pq/tools/ffi.sh; the C
compiler only builds the thin extension layer (clever_pq/_native.c).

Environment:
  CLEVER_PQ_LIB  the static library. Default: ../../out/ffi/pq/lib/<target>/libclv_pq.a
  CLEVER_PQ_H    its header, scanned to detect which algorithm families are exported.
                 Default: ../../include/clever_pq.h
"""

import os
import platform
import shutil
import sys

from setuptools import Extension, setup

HERE = os.path.dirname(os.path.abspath(__file__))
PACKAGE = os.path.normpath(os.path.join(HERE, "..", ".."))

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


def target():
    """The target names of tools/ffi/ship.py."""
    machine = platform.machine().lower()
    machine = {"aarch64": "arm64", "amd64": "x86_64"}.get(machine, machine)
    return f"{platform.system().lower()}-{machine}"


def resolve_input(name, default, hint):
    path = os.path.abspath(os.environ.get(name) or os.path.join(PACKAGE, default))
    if not os.path.isfile(path):
        sys.exit(f"clever-pq: {path} does not exist. {hint}, or set {name}.")
    return path


library = resolve_input("CLEVER_PQ_LIB", f"out/ffi/pq/lib/{target()}/libclv_pq.a",
                        "Run crypto/pq/tools/ffi.sh (Direct LLVM; needs clever and LLVM)")
header = resolve_input("CLEVER_PQ_H", "include/clever_pq.h", "Build from a repository checkout")
with open(header, encoding="utf-8") as f:
    exported = f.read()
macros, found = [], []
for family, (macro, symbols) in FAMILIES.items():
    present = [s for s in symbols if s + "(" in exported]
    if len(present) == len(symbols):
        macros.append((macro, "1"))
        found.append(family)
    elif present:
        sys.exit(f"clever-pq: {header} exports only {len(present)}/{len(symbols)} {family} symbols")
if not found:
    sys.exit(f"clever-pq: {header} exports no ML-KEM, ML-DSA or SLH-DSA functions")
print(f"clever-pq: building {', '.join(found)} from {library}")
inputs = [(p, os.path.getsize(p), os.path.getmtime(p)) for p in (library, header)]

# setuptools reuses objects in build/ by timestamp only; it does not notice a different
# library or family macros. Start from a clean build/ whenever those change.
stamp_dir = os.path.join(HERE, "build")
stamp_path = os.path.join(stamp_dir, ".clever_pq_config")
stamp = repr((inputs, macros))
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
    ext_modules=[
        Extension(
            "clever_pq._native",
            sources=["clever_pq/_native.c"],
            define_macros=macros,
            extra_objects=[library],
            extra_compile_args=["-O2"],
        )
    ],
)
