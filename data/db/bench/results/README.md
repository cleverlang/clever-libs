# Archived runs

Every line each run printed is kept. The engine is the same in both.

- `round1`: the first archived run: 72 wins, 1 tie, 1 loss by the same rules. It lacks workloads
  4c and 4d (clever-db's row cursor), so `BENCHMARKS.md` is not generated from it.
- `round2`: adds 4c and 4d: 88 wins, 0 ties, 8 losses. `BENCHMARKS.md` is generated from it.

Before each tier of `round2` the script waited up to four minutes for a one-minute load below 3 and
then went ahead; the load it found is in each log. It was not a quiet host for the whole run: up
to 12 on 18 cores, from sessions that do not take the benchmark lock.
