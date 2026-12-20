#!/usr/bin/env bash
# The gate: everything that must hold before a commit (README.md, "Tests").
#
#   tests/run.sh            fuzzing at 20,000 inputs per campaign
#   tests/run.sh --full     200,000 per campaign
#
#  1. obligations: `clever check`; no `unsafe`; `clever prove` of src/yaml.clvr (every
#     export's @noabort(strict) obligations: exactly the lines of tests/noabort.expect) and
#     src/laws.clvr (each law proven, or listed in tests/tested_laws.txt with its reason and
#     passing `clever test`); `clever c --require-noabort`; no C or wasm trap site left
#     (tools/sites.py)
#  2. builds: tools/dist.sh into out/test/dist (C, header, wasm by the LLVM route and by
#     `clever wasm --direct`, strict translation validation)
#  3. on BOTH wasm builds, against js-yaml 4.1.0 (the library clevertools ships):
#     - the official yaml-test-suite (data-2022-01-17, fetched into tests/third_party):
#       every case gives js-yaml's JSON (loadAll), or its error reason and mark
#     - smoke cases; differential fuzzing (mutated suite inputs and generated documents)
#     - JSON -> YAML: generated JSON texts, byte for byte js-yaml's dump
#     - large documents (100 KB, 4 MB, 5 MB) both ways
#     - the wrapper's validate (yaml.load / loadAll's verdict and reason) and tidy
#       (yaml.dump of the loaded data), lone surrogates in JS strings included
#  4. the C build (clang -O2 and ASan/UBSan) against the wasm on every suite input
#  5. a Clever program importing the package (tests/native) converts as the wasm does
#  6. dist/ regenerates byte for byte
#
# Expected outputs never come from the code under test: they are js-yaml's (and the suite's).
# Mapping keys that are dates stringify in the host's time zone in JS (String(date)); the
# fuzzer runs with TZ=UTC, which is what clever-yaml writes (README.md, "Differences").
# Heavy steps take the host lock (tools/heavy.sh). Needs node, clang, git (first run).
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
C=tools/clever.sh
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
NFUZZ=20000; [[ $full == 1 ]] && NFUZZ=200000

step "obligations"
$C check src/yaml.clvr > /dev/null
! grep -nw unsafe src/*.clvr || fail "unsafe in src/"
for f in src/yaml.clvr src/laws.clvr; do
  base=$(basename "$f" .clvr)
  tools/heavy.sh tools/prove.sh "$f" "$OUT/$base.proofs.json" > "$OUT/prove-$base.log" 2>&1 \
    || { cat "$OUT/prove-$base.log"; fail "clever prove $f"; }
  log="$OUT/prove-$base.log"
  if grep -Eq '^(FAILED|failed)|^prove: killed' "$log"; then cat "$log"; fail "a proof of $f fails"; fi
  for law in $(grep -E '^unproven' "$log" | awk '{print $2}'); do
    grep -q "^$f $law " tests/tested_laws.txt || fail "$f: law $law is neither proven nor in tests/tested_laws.txt"
    $C test "$f" --law "$law" --n 20000 > "$OUT/test.log" 2>&1 || { cat "$OUT/test.log"; fail "$f: law $law fails its test"; }
  done
  echo "   $f: $(grep -c '^proven' "$log" || true) laws proven, $(grep -c '^unproven' "$log" || true) tested"
done
grep '^noabort' "$OUT/prove-yaml.log" | sed -E 's/ +/ /g' > "$OUT/noabort.txt"
diff -u tests/noabort.expect "$OUT/noabort.txt" || fail "the @noabort obligations differ from tests/noabort.expect"
$C c src/yaml.clvr --require-noabort -o "$OUT/yaml.c" > "$OUT/noabort.log" 2>&1 || { cat "$OUT/noabort.log"; fail "--require-noabort"; }
for t in c wasm; do
  s=$(python3 -I tools/sites.py src/yaml.clvr --target $t 2>&1 | grep -c '^src/' || true)
  [[ $s == 0 ]] || { python3 -I tools/sites.py src/yaml.clvr --target $t; fail "$t trap sites left"; }
done
echo "   $(wc -l < tests/noabort.expect | tr -d ' ') exports @noabort(strict), proven; no C or wasm trap site left; 0 unsafe"

step "builds"
tools/dist.sh "$OUT/dist"

step "yaml-test-suite"
SUITE=tests/third_party/yaml-test-suite
if [[ ! -d $SUITE ]]; then
  git clone -q --depth 1 --branch data-2022-01-17 https://github.com/yaml/yaml-test-suite.git "$SUITE" \
    || fail "could not fetch the yaml-test-suite (network?) into $SUITE"
fi

for w in "$OUT/dist/clever_yaml.wasm" "$OUT/dist/clever_yaml.direct.wasm"; do
  step "differential vs js-yaml 4.1.0: $(basename "$w")"
  export CLEVER_YAML_WASM=$w
  node tests/smoke.mjs | tail -1 | tee "$OUT/smoke.log"; grep -q ' bad 0$' "$OUT/smoke.log" || fail "smoke"
  node tests/suite.mjs || fail "yaml-test-suite: differs from js-yaml"
  TZ=UTC node tests/fuzz.mjs "$NFUZZ" "$RANDOM" || fail "fuzz"
  node tests/dump.mjs "$NFUZZ" "$RANDOM" || fail "dump"
  node tests/big.mjs || fail "large documents"
  TZ=UTC node tests/api.mjs || fail "validate / tidy"
  unset CLEVER_YAML_WASM
done

step "the C build against the wasm"
clang -O2 -w -I "$OUT/dist" tests/c/yj.c "$OUT/dist/clever_yaml.c" -o "$OUT/yj"
CLEVER_YAML_WASM=$OUT/dist/clever_yaml.wasm node tests/cdiff.mjs "$OUT/yj" || fail "C build differs"
clang -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all -I "$OUT/dist" tests/c/yj.c "$OUT/dist/clever_yaml.c" -o "$OUT/yj_asan"
CLEVER_YAML_WASM=$OUT/dist/clever_yaml.wasm node tests/cdiff.mjs "$OUT/yj_asan" || fail "C build (ASan/UBSan) differs"

step "a Clever program importing the package"
(cd tests && ../$C build native -o "../$OUT/native" --target exe > /dev/null) || fail "tests/native does not build (clever lock tests/native after reviewing a surface change)"
for f in "$OUT/big.yaml" $SUITE/2AUY/in.yaml $SUITE/7ZZ5/in.yaml $SUITE/M7A3/in.yaml; do
  want=$(CLEVER_YAML_WASM=$OUT/dist/clever_yaml.wasm node -e 'import("./tests/yaml.mjs").then(({open})=>{const r=open("x").toJson(require("fs").readFileSync(process.argv[1]));process.stdout.write(r.json??"error "+r.error.code)})' "$f")
  got=$("$OUT/native/yj" "$f" || true)
  [[ "$want" == "$got" ]] || fail "tests/native differs from the wasm on $f"
done
echo "   tests/native: equal to the wasm"

step "dist/ is current"
for f in clever_yaml.c clever_yaml.h clever_yaml.wasm clever_yaml.direct.wasm; do
  cmp -s "$OUT/dist/$f" "dist/$f" || fail "dist/$f differs from what the sources and this compiler give: run tools/dist.sh"
done
echo "== all passed"
