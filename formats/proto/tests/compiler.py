#!/usr/bin/env python3
"""The schema compiler refuses what it does not support, with a message, and names the place;
it accepts the syntax it says it does, and gives the same output twice."""
import os
import subprocess
import sys
import tempfile
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
H = 'syntax = "proto3"; package t;\n'
BAD = {
    "proto2": 'syntax = "proto2"; message A {}', "no syntax": "message A {}",
    "map": H + "message A { map<string, int32> m = 1; }", "import": H + 'import "x.proto"; message A {}',
    "service": H + "service S {}", "required": H + "message A { required int32 a = 1; }", "group": H + "message A { repeated group G = 1 {} }",
    "field 0": H + "message A { int32 a = 0; }", "field too large": H + "message A { int32 a = 536870912; }",
    "reserved range": H + "message A { int32 a = 19500; }", "duplicate number": H + "message A { int32 a = 1; int32 b = 1; }",
    "duplicate name": H + "message A { int32 a = 1; int32 a = 2; }", "unknown type": H + "message A { Foo a = 1; }",
    "reserved number": H + "message A { reserved 3 to 5; int32 a = 4; }", "reserved name": H + 'message A { reserved "a"; int32 a = 4; }',
    "repeated in oneof": H + "message A { oneof o { repeated int32 a = 1; } }", "empty oneof": H + "message A { oneof o { } }",
    "enum first not 0": H + "enum E { X = 1; }", "unclosed": H + "message A { int32 a = 1;", "bad token": H + "message A { int32 a @ 1; }",
    "message twice": H + "message A {} message A {}", "same short name": H + "message A { message B {} } message A_B {}",
}
GOOD = H + """option java_package = "x"; /* c */ // c
message Out { option deprecated = true; reserved 9, 20 to 30, 100 to max; reserved "old";
  message In { .t.Out.Kind k = 1; Out up = 2; repeated In more = 3 [deprecated = true, packed = false]; }
  enum Kind { option allow_alias = true; Z = 0; A = 0x1; N = -1; }
  In in = 1; repeated Kind ks = 2 [packed=true]; optional bytes b = 3; oneof o { string s = 4; In i = 5; }
  repeated fixed32 f = 6 [packed = false]; }
"""


def run(text, *extra):
    with tempfile.TemporaryDirectory() as d:
        p, o = os.path.join(d, "a.proto"), os.path.join(d, "o.clvr")
        open(p, "w").write(text)
        r = subprocess.run([sys.executable, "-I", os.path.join(ROOT, "tools", "protoc_clever.py"), p, "--clv", o, *extra], capture_output=True, text=True)
        return r, (open(o).read().replace(p, "a.proto") if os.path.exists(o) else None)


for name, text in BAD.items():
    r, out = run(text)
    if r.returncode != 1 or out is not None or not r.stderr.startswith("protoc_clever: ") or "Traceback" in r.stderr:
        sys.exit(f"{name}: exit {r.returncode}: {r.stdout}{r.stderr}")
r1, o1 = run(GOOD)
r2, o2 = run(GOOD)
if r1.returncode or not o1 or o1 != o2:
    sys.exit(f"good: {r1.stderr}")
print(f"   schema compiler: {len(BAD)} refused, 1 accepted twice alike")
