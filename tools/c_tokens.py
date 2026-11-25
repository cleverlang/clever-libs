#!/usr/bin/env python3
"""Counts trap and heap tokens in C source, comments and string literals removed.

    python3 -I tools/c_tokens.py FILE      prints `TRAPS HEAP`, exit 1 if TRAPS is not 0

Before it answers it checks itself: a planted token must be found, one in a comment or a
string must not, and the stripped file must still hold code (it did not eat the file).
"""
import re
import sys

STRIP = re.compile(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)
TRAPS = re.compile(r"\b(?:__builtin_trap|__builtin_unreachable|__builtin_debugtrap|clv_trap\w*|abort|_Exit|exit|assert|raise)\b")
HEAP = re.compile(r"\b(?:malloc|calloc|realloc|free|aligned_alloc|alloca|__builtin_alloca)\b")


def strip(s):
    return STRIP.sub(" ", s)


def count(s):
    c = strip(s)
    return len(TRAPS.findall(c)), len(HEAP.findall(c)), c


src = open(sys.argv[1]).read()
assert count('int f(void){ __builtin_trap(); abort(); free(0); }')[:2] == (2, 1)
assert count('/* __builtin_trap() */ // abort\nchar *s = "abort"; int noabort;')[:2] == (0, 0)
t, h, code = count(src)
assert code.count("quic_unprotect") >= 2 and len(code) > len(src) // 2, "the stripped file is not the program"
assert count(src + "\nvoid planted(void){ __builtin_trap(); }\n")[0] == t + 1
print(t, h)
sys.exit(t != 0)
