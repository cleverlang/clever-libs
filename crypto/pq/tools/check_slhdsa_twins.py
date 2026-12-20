#!/usr/bin/env python3
"""Check that the optimized native assembly still runs both twin computations."""
import collections
import re
import sys

MIN_CALLS = {
    "__slhSignMessage": {"__slhPrfMessage": 2, "__slhForsSign": 2, "__slhTreeHash": 2},
    "clv_s_slhdsa_prepare": {"__slhPrfMessage": 2},
    "clv_s_slhdsa_fors_job": {"__slhTreeHash": 2},
    "clv_s_slhdsa_xmss_job": {"__slhTreeHash": 2},
    "clv_s_slhdsa_cache_build_job": {"__slhBuildTreeTable": 2},
}

LABEL = re.compile(r"^_?(\w+):")
CALL = re.compile(r"^\s*(?:bl|callq?)\s+_?(\w+)")


def main(path):
    counts = collections.defaultdict(collections.Counter)
    owner = ""
    with open(path, encoding="utf-8") as assembly:
        for line in assembly:
            if label := LABEL.match(line):
                name = label[1]
                if name.startswith("clv_") or name.startswith("slhdsa_") or name.startswith("pq_"):
                    owner = next((fn for fn in MIN_CALLS if name.endswith(fn)), "")
            if owner and (call := CALL.match(line)):
                for target in MIN_CALLS[owner]:
                    if call[1].endswith(target):
                        counts[owner][target] += 1
    for owner, targets in MIN_CALLS.items():
        for target, expected in targets.items():
            observed = counts[owner][target]
            if observed < expected:
                raise SystemExit(f"{owner}: {observed} calls to {target}, need at least {expected}")
    print("SLH-DSA twin computations present in optimized native assembly")


if __name__ == "__main__":
    main(sys.argv[1])
