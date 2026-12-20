"""clever-pq: formally verified, constant-time post-quantum cryptography.

* SLH-DSA (FIPS 205), all 12 parameter sets: :class:`SlhDsa`, e.g. ``SLH_DSA_SHA2_128F``
* ML-KEM (FIPS 203): :class:`MlKem` -- ``ML_KEM_768``, ``ML_KEM_1024``
* ML-DSA (FIPS 204): :class:`MlDsa` -- ``ML_DSA_44``, ``ML_DSA_65``, ``ML_DSA_87``

>>> import clever_pq
>>> p = clever_pq.SLH_DSA_SHA2_128F
>>> pk, sk = p.keygen()
>>> sig = p.sign(sk, b"hello")              # hedged with os.urandom by default
>>> p.verify(pk, b"hello", sig)
True

Signing is hedged (fresh ``os.urandom`` randomness) unless ``deterministic=True`` or explicit
randomness is passed. Verification never raises on malformed input; it returns ``False``.
The GIL is released while the C code runs, so threads sign/verify in parallel.
"""

from __future__ import annotations

import enum
import os
from typing import Tuple, Union

try:
    from . import _native
except ImportError as e:  # pragma: no cover
    raise ImportError(
        "clever_pq._native is not built. If you are running from the bindings/python source "
        "tree, the unbuilt clever_pq/ directory is shadowing the installed package: install "
        "with `pip install .` and run from another directory (e.g. tests/).") from e

__all__ = [
    "CleverPQError", "FaultDetectedError", "PreHash", "SlhDsa", "MlKem", "MlDsa",
    "available", "slh_dsa", "SLH_DSA_PARAMS",
    "keygen", "keygen_internal", "sign", "sign_hardened", "sign_internal", "sign_prehash",
    "verify", "verify_internal", "verify_prehash",
]

Buffer = Union[bytes, bytearray, memoryview]

_SIGN_INTERNAL, _SIGN_PURE, _SIGN_HARDENED, _SIGN_PREHASH = 0, 1, 2, 3


class CleverPQError(Exception):
    """An operation failed (other than verification, which returns ``False``)."""


class FaultDetectedError(CleverPQError):
    """The fault-hardened signer's self-check failed; no signature was released."""


def available() -> frozenset:
    """The algorithm families compiled into this build: a subset of
    ``{"slh_dsa", "ml_kem", "ml_dsa"}``."""
    return _native.FAMILIES


def _require(family: str, name: str) -> None:
    if family not in _native.FAMILIES:
        raise RuntimeError(
            f"{name} is not compiled into this build of clever_pq (it has "
            f"{sorted(_native.FAMILIES)}); rebuild with CLEVER_PQ_C/CLEVER_PQ_H pointing at a "
            "clever-pq C source that exports it")


def _ctx(ctx: Buffer) -> Buffer:
    if len(ctx) > 255:
        raise ValueError(f"context must be at most 255 bytes, got {len(ctx)}")
    return ctx


def _hedge(n: int, deterministic: bool, randomness) -> Tuple[bytes, bool]:
    if deterministic:
        if randomness is not None:
            raise ValueError("pass either deterministic=True or explicit randomness, not both")
        return bytes(n), False
    if randomness is None:
        return os.urandom(n), True
    if len(randomness) != n:
        raise ValueError(f"randomness must be {n} bytes, got {len(randomness)}")
    return randomness, True


# --------------------------------------------------------------------------- SLH-DSA


class PreHash(enum.IntEnum):
    """HashSLH-DSA pre-hash functions; the value is the C ABI ``ph_id``."""

    SHA2_256 = 1
    SHA2_512 = 2
    SHAKE_128 = 3
    SHAKE_256 = 4
    SHA2_224 = 5
    SHA2_384 = 6
    SHA2_512_224 = 7
    SHA2_512_256 = 8
    SHA3_224 = 9
    SHA3_256 = 10
    SHA3_384 = 11
    SHA3_512 = 12

    @property
    def acvp_name(self) -> str:
        """The ACVP ``hashAlg`` name, e.g. ``"SHA2-512/256"``."""
        return self.name.replace("SHA2_512_", "SHA2-512/").replace("_", "-")

    @classmethod
    def parse(cls, value: Union["PreHash", int, str]) -> "PreHash":
        """Accepts a member, a ``ph_id`` (1..12), or a name such as ``"SHA2-256"``/``"sha3_512"``."""
        if isinstance(value, cls):
            return value
        if isinstance(value, int):
            return cls(value)
        key = value.strip().upper().replace("/", "_").replace("-", "_")
        try:
            return cls[key]
        except KeyError:
            raise ValueError(f"unknown pre-hash {value!r}") from None


PreHashLike = Union[PreHash, int, str]


class SlhDsa:
    """One SLH-DSA parameter set. Use the module constants (``SLH_DSA_SHA2_128S``, ...) or
    :func:`slh_dsa` rather than constructing this directly."""

    __slots__ = ("_i", "tag", "name", "n", "public_key_size", "secret_key_size", "signature_size")

    def __init__(self, index: int, tag: str, n: int, pk: int, sk: int, sig: int):
        self._i = index
        self.tag = tag
        hash_, size = tag.split("_")
        self.name = f"SLH-DSA-{hash_.upper()}-{size}"
        self.n = n
        self.public_key_size = pk
        self.secret_key_size = sk
        self.signature_size = sig

    def __repr__(self) -> str:
        return f"<SlhDsa {self.name}>"

    # -- key generation
    def keygen_internal(self, sk_seed: Buffer, sk_prf: Buffer, pk_seed: Buffer) -> Tuple[bytes, bytes]:
        """FIPS 205 Algorithm 18. Returns ``(public_key, secret_key)``."""
        return _native.slh_keygen_internal(self._i, sk_seed, sk_prf, pk_seed)

    def keygen(self) -> Tuple[bytes, bytes]:
        """FIPS 205 Algorithm 21 with ``os.urandom`` seeds. Returns ``(public_key, secret_key)``."""
        n = self.n
        seed = os.urandom(3 * n)
        return self.keygen_internal(seed[:n], seed[n:2 * n], seed[2 * n:])

    # -- signing
    def _sign(self, mode: int, sk, msg, ctx, ph: int, deterministic, addrnd) -> bytes:
        rnd, hedged = _hedge(self.n, deterministic, addrnd)
        sig = _native.slh_sign(self._i, mode, sk, msg, _ctx(ctx), ph, rnd, hedged)
        if sig is None:
            if mode == _SIGN_HARDENED:
                raise FaultDetectedError(f"{self.name}: fault detected while signing")
            raise CleverPQError(f"{self.name}: signing failed")
        return sig

    def sign(self, sk: Buffer, msg: Buffer, ctx: Buffer = b"", *, deterministic: bool = False,
             addrnd: Buffer | None = None) -> bytes:
        """FIPS 205 Algorithm 22 (pure SLH-DSA) over ``msg`` with context ``ctx`` (<= 255 bytes).

        Hedged with ``os.urandom`` by default; ``deterministic=True`` uses ``opt_rand = PK.seed``;
        ``addrnd`` supplies explicit ``n``-byte randomness."""
        return self._sign(_SIGN_PURE, sk, msg, ctx, 0, deterministic, addrnd)

    def sign_hardened(self, sk: Buffer, msg: Buffer, ctx: Buffer = b"", *,
                      deterministic: bool = False, addrnd: Buffer | None = None) -> bytes:
        """Like :meth:`sign`, but recomputes and verifies before releasing the signature.
        Raises :class:`FaultDetectedError` on a fault or an inconsistent secret key."""
        return self._sign(_SIGN_HARDENED, sk, msg, ctx, 0, deterministic, addrnd)

    def sign_internal(self, sk: Buffer, msg: Buffer, *, deterministic: bool = False,
                      addrnd: Buffer | None = None) -> bytes:
        """FIPS 205 Algorithm 19 over the raw message (no domain separator or context)."""
        return self._sign(_SIGN_INTERNAL, sk, msg, b"", 0, deterministic, addrnd)

    def sign_prehash(self, sk: Buffer, msg: Buffer, ph: PreHashLike, ctx: Buffer = b"", *,
                     deterministic: bool = False, addrnd: Buffer | None = None) -> bytes:
        """FIPS 205 Algorithm 23 (HashSLH-DSA). ``msg`` is the raw message; the library hashes it
        with ``ph`` (a :class:`PreHash`, ``ph_id`` or name such as ``"SHA2-256"``)."""
        return self._sign(_SIGN_PREHASH, sk, msg, ctx, PreHash.parse(ph), deterministic, addrnd)

    # -- verification
    def _verify(self, mode: int, pk, msg, sig, ctx, ph: int) -> bool:
        if (len(pk) != self.public_key_size or len(sig) != self.signature_size
                or len(ctx) > 255):
            return False
        return _native.slh_verify(self._i, mode, pk, msg, ctx, ph, sig)

    def verify(self, pk: Buffer, msg: Buffer, sig: Buffer, ctx: Buffer = b"") -> bool:
        """FIPS 205 Algorithm 24. ``False`` for any invalid or malformed input."""
        return self._verify(_SIGN_PURE, pk, msg, sig, ctx, 0)

    def verify_internal(self, pk: Buffer, msg: Buffer, sig: Buffer) -> bool:
        """FIPS 205 Algorithm 20 over the raw message."""
        return self._verify(_SIGN_INTERNAL, pk, msg, sig, b"", 0)

    def verify_prehash(self, pk: Buffer, msg: Buffer, sig: Buffer, ph: PreHashLike,
                       ctx: Buffer = b"") -> bool:
        """FIPS 205 Algorithm 25 (HashSLH-DSA) over the raw message."""
        try:
            ph = PreHash.parse(ph)
        except ValueError:
            return False
        return self._verify(_SIGN_PREHASH, pk, msg, sig, ctx, ph)


SLH_DSA_PARAMS: Tuple[SlhDsa, ...] = (
    tuple(SlhDsa(i, *row) for i, row in enumerate(_native.slh_params()))
    if "slh_dsa" in _native.FAMILIES else ()
)
_SLH_BY_KEY = {}
for _p in SLH_DSA_PARAMS:
    _SLH_BY_KEY[_p.tag] = _p
    globals()["SLH_DSA_" + _p.tag.upper()] = _p
    __all__.append("SLH_DSA_" + _p.tag.upper())


def slh_dsa(param: Union[SlhDsa, str]) -> SlhDsa:
    """Looks up a parameter set: ``"SLH-DSA-SHA2-128s"``, ``"sha2_128s"``, ``"SHAKE-256F"``, ..."""
    if isinstance(param, SlhDsa):
        return param
    _require("slh_dsa", "SLH-DSA")
    key = param.strip().lower().replace("-", "_")
    key = key[len("slh_dsa_"):] if key.startswith("slh_dsa_") else key
    try:
        return _SLH_BY_KEY[key]
    except KeyError:
        raise ValueError(f"unknown SLH-DSA parameter set {param!r}; choose from "
                         f"{[p.name for p in SLH_DSA_PARAMS]}") from None


ParamLike = Union[SlhDsa, str]


def keygen(param: ParamLike) -> Tuple[bytes, bytes]:
    """SLH-DSA key generation. Returns ``(public_key, secret_key)``."""
    return slh_dsa(param).keygen()


def keygen_internal(param: ParamLike, sk_seed: Buffer, sk_prf: Buffer, pk_seed: Buffer):
    """SLH-DSA key generation from explicit seeds (FIPS 205 Algorithm 18)."""
    return slh_dsa(param).keygen_internal(sk_seed, sk_prf, pk_seed)


def sign(param: ParamLike, sk: Buffer, msg: Buffer, ctx: Buffer = b"", **kw) -> bytes:
    """Pure SLH-DSA signature (hedged with ``os.urandom`` by default)."""
    return slh_dsa(param).sign(sk, msg, ctx, **kw)


def sign_hardened(param: ParamLike, sk: Buffer, msg: Buffer, ctx: Buffer = b"", **kw) -> bytes:
    """Fault-hardened pure SLH-DSA signature."""
    return slh_dsa(param).sign_hardened(sk, msg, ctx, **kw)


def sign_internal(param: ParamLike, sk: Buffer, msg: Buffer, **kw) -> bytes:
    """SLH-DSA signature over the raw message (FIPS 205 Algorithm 19)."""
    return slh_dsa(param).sign_internal(sk, msg, **kw)


def sign_prehash(param: ParamLike, sk: Buffer, msg: Buffer, ph: PreHashLike, ctx: Buffer = b"",
                 **kw) -> bytes:
    """HashSLH-DSA signature."""
    return slh_dsa(param).sign_prehash(sk, msg, ph, ctx, **kw)


def verify(param: ParamLike, pk: Buffer, msg: Buffer, sig: Buffer, ctx: Buffer = b"") -> bool:
    """Pure SLH-DSA verification."""
    return slh_dsa(param).verify(pk, msg, sig, ctx)


def verify_internal(param: ParamLike, pk: Buffer, msg: Buffer, sig: Buffer) -> bool:
    """SLH-DSA verification over the raw message."""
    return slh_dsa(param).verify_internal(pk, msg, sig)


def verify_prehash(param: ParamLike, pk: Buffer, msg: Buffer, sig: Buffer, ph: PreHashLike,
                   ctx: Buffer = b"") -> bool:
    """HashSLH-DSA verification."""
    return slh_dsa(param).verify_prehash(pk, msg, sig, ph, ctx)


# --------------------------------------------------------------------------- ML-KEM


class MlKem:
    """An ML-KEM parameter set (``ML_KEM_768`` or ``ML_KEM_1024``)."""

    __slots__ = ("_i", "name", "encaps_key_size", "decaps_key_size", "ciphertext_size")
    shared_secret_size = 32

    def __init__(self, index: int, name: str, ek: int, dk: int, ct: int):
        self._i, self.name = index, name
        self.encaps_key_size, self.decaps_key_size, self.ciphertext_size = ek, dk, ct

    def __repr__(self) -> str:
        return f"<MlKem {self.name}>"

    def keygen_internal(self, d: Buffer, z: Buffer) -> Tuple[bytes, bytes]:
        """FIPS 203 Algorithm 16. Returns ``(encapsulation_key, decapsulation_key)``."""
        _require("ml_kem", self.name)
        return _native.mlkem_keygen_internal(self._i, d, z)

    def keygen(self) -> Tuple[bytes, bytes]:
        """FIPS 203 Algorithm 19 with ``os.urandom`` seeds."""
        seed = os.urandom(64)
        return self.keygen_internal(seed[:32], seed[32:])

    def check_encaps_key(self, ek: Buffer) -> bool:
        """FIPS 203 section 7.2 input check."""
        _require("ml_kem", self.name)
        return len(ek) == self.encaps_key_size and _native.mlkem_check_ek(self._i, ek)

    def check_decaps_key(self, dk: Buffer) -> bool:
        """FIPS 203 section 7.3 input check."""
        _require("ml_kem", self.name)
        return len(dk) == self.decaps_key_size and _native.mlkem_check_dk(self._i, dk)

    def encaps_internal(self, ek: Buffer, m: Buffer) -> Tuple[bytes, bytes]:
        """FIPS 203 Algorithm 17 with explicit 32-byte ``m`` (after the 7.2 key check).
        Returns ``(ciphertext, shared_secret)``."""
        if not self.check_encaps_key(ek):
            raise ValueError(f"{self.name}: invalid encapsulation key")
        return _native.mlkem_encaps_internal(self._i, ek, m)

    def encaps(self, ek: Buffer) -> Tuple[bytes, bytes]:
        """FIPS 203 Algorithm 20. Returns ``(ciphertext, shared_secret)``."""
        return self.encaps_internal(ek, os.urandom(32))

    def decaps(self, dk: Buffer, ct: Buffer) -> bytes:
        """FIPS 203 Algorithm 21 (after the 7.3 key check). Implicit rejection: a tampered
        ciphertext yields a pseudorandom secret, not an error."""
        if not self.check_decaps_key(dk):
            raise ValueError(f"{self.name}: invalid decapsulation key")
        return _native.mlkem_decaps(self._i, dk, ct)


ML_KEM_768 = MlKem(0, "ML-KEM-768", 1184, 2400, 1088)
ML_KEM_1024 = MlKem(1, "ML-KEM-1024", 1568, 3168, 1568)
__all__ += ["ML_KEM_768", "ML_KEM_1024"]


# --------------------------------------------------------------------------- ML-DSA

_DSA_INTERNAL, _DSA_PURE, _DSA_MU = 0, 1, 2


class MlDsa:
    """An ML-DSA parameter set (``ML_DSA_44``, ``ML_DSA_65`` or ``ML_DSA_87``)."""

    __slots__ = ("_i", "name", "public_key_size", "secret_key_size", "signature_size")

    def __init__(self, index: int, name: str, pk: int, sk: int, sig: int):
        self._i, self.name = index, name
        self.public_key_size, self.secret_key_size, self.signature_size = pk, sk, sig

    def __repr__(self) -> str:
        return f"<MlDsa {self.name}>"

    def keygen_internal(self, xi: Buffer) -> Tuple[bytes, bytes]:
        """FIPS 204 Algorithm 6. Returns ``(public_key, secret_key)``."""
        _require("ml_dsa", self.name)
        return _native.mldsa_keygen_internal(self._i, xi)

    def keygen(self) -> Tuple[bytes, bytes]:
        """FIPS 204 Algorithm 1 with an ``os.urandom`` seed."""
        return self.keygen_internal(os.urandom(32))

    def _sign(self, mode, sk, msg, ctx, deterministic, rnd) -> bytes:
        _require("ml_dsa", self.name)
        r, _ = _hedge(32, deterministic, rnd)
        sig = _native.mldsa_sign(self._i, mode, sk, msg, _ctx(ctx), r)
        if sig is None:
            raise CleverPQError(f"{self.name}: signing failed")
        return sig

    def sign(self, sk: Buffer, msg: Buffer, ctx: Buffer = b"", *, deterministic: bool = False,
             rnd: Buffer | None = None) -> bytes:
        """FIPS 204 Algorithm 2 (hedged with ``os.urandom`` by default)."""
        return self._sign(_DSA_PURE, sk, msg, ctx, deterministic, rnd)

    def sign_internal(self, sk: Buffer, msg: Buffer, *, deterministic: bool = False,
                      rnd: Buffer | None = None) -> bytes:
        """FIPS 204 Algorithm 7 over the raw message."""
        return self._sign(_DSA_INTERNAL, sk, msg, b"", deterministic, rnd)

    def sign_mu(self, sk: Buffer, mu: Buffer, *, deterministic: bool = False,
                rnd: Buffer | None = None) -> bytes:
        """Signs an externally computed 64-byte message representative ``mu``."""
        return self._sign(_DSA_MU, sk, mu, b"", deterministic, rnd)

    def _verify(self, mode, pk, msg, sig, ctx) -> bool:
        _require("ml_dsa", self.name)
        if (len(pk) != self.public_key_size or len(sig) != self.signature_size or len(ctx) > 255
                or (mode == _DSA_MU and len(msg) != 64)):
            return False
        return _native.mldsa_verify(self._i, mode, pk, msg, ctx, sig)

    def verify(self, pk: Buffer, msg: Buffer, sig: Buffer, ctx: Buffer = b"") -> bool:
        """FIPS 204 Algorithm 3."""
        return self._verify(_DSA_PURE, pk, msg, sig, ctx)

    def verify_internal(self, pk: Buffer, msg: Buffer, sig: Buffer) -> bool:
        """FIPS 204 Algorithm 8 over the raw message."""
        return self._verify(_DSA_INTERNAL, pk, msg, sig, b"")

    def verify_mu(self, pk: Buffer, mu: Buffer, sig: Buffer) -> bool:
        """Verifies a signature over an external 64-byte ``mu``."""
        return self._verify(_DSA_MU, pk, mu, sig, b"")


ML_DSA_44 = MlDsa(0, "ML-DSA-44", 1312, 2560, 2420)
ML_DSA_65 = MlDsa(1, "ML-DSA-65", 1952, 4032, 3309)
ML_DSA_87 = MlDsa(2, "ML-DSA-87", 2592, 4896, 4627)
__all__ += ["ML_DSA_44", "ML_DSA_65", "ML_DSA_87"]
