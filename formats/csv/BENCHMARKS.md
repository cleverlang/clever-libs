# Benchmarks

Measured 2026-12-25 23:59 by `bench/run.py --reps 5 --rounds 3` on an Apple M5 Max (18 cores, macOS 27.4),
clever 0.4.5 `--release`, rustc 1.100.1 (`opt-level = 3`, fat LTO, one codegen unit), Python 3.15.2. One thread
unless the operation says `parallel`. Every number is the median of 15 runs (Python: of 2). The machine was
not idle: its load average was 9.2 before and 8.0 after on 18 cores, and
the programs took turns so that this falls on all of them. Expect 10% from one run to the next, more on
the parallel rows.

    python3 bench/generate.py
    python3 bench/run.py --reps 5 --rounds 3 --out results.json

## The short of it

- Against Rust's `csv` 1.4.0: faster in all 72 cells, 1.13× to 67×, 3.9× in the geometric mean. The
  closest are `read` and `reader` on `narrow`, where a field is one byte, and `quote_all` on `long`.
- Against `simd-csv` 0.19.0: slower in 5 of its 28 cells (and 2.4× faster in the geometric mean).
  4 are `read` (`small` 1.20×, `large` 1.01×, `wide` 1.21×, `narrow` 1.37× the time): its reader lends the record out
  of its buffer, and CleverLang, which cannot return a borrow, copies each record into a `Record`. The other is
  `parse` of very long fields (1.41×), where `parseWith` spends its time on copying the input;
  `parseOwned` does not copy it and takes 0.84 ms.
- Many cores help from about a megabyte on, and not for `long`: those fields are found by a loop that is
  already limited by memory, and the parallel version takes longer than the one on one core.

## What is compared

The libraries do not make the same thing, and `parse` flatters clever-csv for that reason: it writes four
bytes a field and leaves the fields in the input, and what has doubled quotes is decoded when it is asked
for. Rust's `parse` makes a `Vec` of `ByteRecord`, which copies every field and allocates per record. The rows
`slices` and `fields` include getting at every field, so they are the fair comparison of a parse whose
result is used; `read` and `reader` are the ones for streaming.

| operation | |
|---|---|
| `parse` | the input into a table. clever: `parseWith`, which copies the input. Rust: `Vec<ByteRecord>`. Python: lists of `str` |
| `owned` | `parseOwned`, without that copy |
| `parallel`, `owned_parallel` | `parseParallel`, `parseOwnedParallel` |
| `slices` | parse, then the length of every field without a copy |
| `fields` | parse, then a copy of every field (Rust: `Vec<Vec<Vec<u8>>>`) |
| `read` | record by record into one `Record`, the length of every field |
| `reader` | the same with a copy of every field |
| `chunks` | `read` through a `ChunkReader` in pieces of 64 KiB, against `read` of csv |
| `validate` | the checks alone. Rust has no such call: it reads into one `ByteRecord` |
| `index`, `index_parallel` | `csvIndex`, `csvIndexParallel` into buffers that are there already, against `csv-core` |
| `serialize` | the parsed table as it was written. clever copies runs of records that would come out unchanged |
| `convert` | the parsed table with tabs and LF |
| `quote_all` | the parsed table with every field quoted |
| `rows` | rows held as nested buffers (Rust: `Vec<Vec<Vec<u8>>>`) |

`(csv strings)` is `csv` with `StringRecord`s, which checks UTF-8; clever-csv does not in these rows
(`requireUtf8` is off, as in `ByteRecord`). `small` is one file of a kilobyte read 5,000 times, so the time
to set up a reader counts. clever-csv and csv must report the same records, fields, bytes and output lengths
(the line `Read:` under each table) or the run stops.

The multi-core operations are a program of their own (`bench/parallel`). A CleverLang program that
contains a `par for` gets the allocator for threads everywhere, and copying a field out takes about 10 ns
in it instead of 5.

## Workloads

- `small`: 1 KB of the rows of `large`.
- `large`: 50 MB, eight columns, some quoted fields. Everyday data.
- `wide`: 20 MB, records of 10,000 columns.
- `long`: 20 MB, fields of about 64 KiB.
- `quoted`: 20 MB, every field with commas, line ends or doubled quotes.
- `unicode`: 20 MB, mostly not ASCII.
- `narrow`: 20 MB, four columns of one digit.
- `malformed_late`: 10 MB with an error at the end; the time until it is reported.

### small

1,028 bytes. Median µs, and GB/s of input for clever-csv.

| operation | clever-csv | GB/s | csv 1.4.0 | simd-csv | Python | against csv |
|---|---:|---:|---:|---:|---:|---:|
| parse | 0.28 | 3.7 | 9.77 | 1.03 | 8.25 | 35.0× |
| slices | 0.63 | 1.6 | 10.32 |  |  | 16.5× |
| fields | 1.37 | 0.7 | 12.43 |  |  | 9.1× |
| read | 0.82 | 1.3 | 9.81 | 0.68 |  | 12.0× |
| reader | 1.63 | 0.6 | 11.03 |  |  | 6.8× |
| validate | 0.14 | 7.4 | 9.28 |  |  | 67.2× |
| serialize | 0.13 | 7.7 | 0.78 | 0.67 | 8.97 | 5.8× |
| convert | 0.35 | 3.0 | 0.80 | 0.68 |  | 2.3× |
| quote_all | 0.47 | 2.2 | 0.87 |  |  | 1.8× |
| rows | 0.40 | 2.6 | 1.03 |  |  | 2.6× |
| owned | 0.26 | 4.0 |  |  |  | 37.6× |
| parallel | 0.29 | 3.5 |  |  |  | 33.4× |
| owned_parallel | 0.26 | 3.9 |  |  |  | 37.2× |
| chunks | 0.83 | 1.2 |  |  |  | 11.8× |
| index | 0.20 | 5.2 |  |  |  | 45.4× |
| index_parallel | 0.36 | 2.9 |  |  |  | 25.0× |
| (csv strings) | | | 10.27 | | | |
| (csv-core) | | | 8.97 | | | |

Read: `ok 17 136 861 1028 997 1286`

### large

50,000,046 bytes. Median ms, and GB/s of input for clever-csv.

| operation | clever-csv | GB/s | csv 1.4.0 | simd-csv | Python | against csv |
|---|---:|---:|---:|---:|---:|---:|
| parse | 13.15 | 3.8 | 88.44 | 56.57 | 472.49 | 6.7× |
| slices | 29.96 | 1.7 | 90.85 |  |  | 3.0× |
| fields | 59.71 | 0.8 | 177.53 |  |  | 3.0× |
| read | 27.96 | 1.8 | 52.38 | 27.71 |  | 1.9× |
| reader | 62.22 | 0.8 | 116.19 |  |  | 1.9× |
| validate | 5.56 | 9.0 | 49.87 |  |  | 9.0× |
| serialize | 12.85 | 3.9 | 50.86 | 49.86 | 419.03 | 4.0× |
| convert | 22.16 | 2.3 | 49.06 | 47.23 |  | 2.2× |
| quote_all | 24.09 | 2.1 | 54.75 |  |  | 2.3× |
| rows | 24.02 | 2.1 | 59.25 |  |  | 2.5× |
| owned | 9.31 | 5.4 |  |  |  | 9.5× |
| parallel | 6.06 | 8.3 |  |  |  | 14.6× |
| owned_parallel | 2.54 | 19.7 |  |  |  | 34.8× |
| chunks | 27.72 | 1.8 |  |  |  | 1.9× |
| index | 8.14 | 6.1 |  |  |  | 5.7× |
| index_parallel | 1.43 | 34.9 |  |  |  | 32.2× |
| (csv strings) | | | 91.47 | | | |
| (csv-core) | | | 46.11 | | | |

Read: `ok 767608 6140864 42323972 50000046 48464836 61514172`

### wide

20,046,828 bytes. Median ms, and GB/s of input for clever-csv.

| operation | clever-csv | GB/s | csv 1.4.0 | simd-csv | Python | against csv |
|---|---:|---:|---:|---:|---:|---:|
| parse | 4.15 | 4.8 | 13.42 | 5.44 | 121.58 | 3.2× |
| slices | 9.67 | 2.1 | 15.04 |  |  | 1.6× |
| fields | 22.69 | 0.9 | 48.35 |  |  | 2.1× |
| read | 8.28 | 2.4 | 13.40 | 6.87 |  | 1.6× |
| reader | 22.42 | 0.9 | 37.38 |  |  | 1.7× |
| validate | 1.83 | 10.9 | 12.60 |  |  | 6.9× |
| serialize | 1.78 | 11.2 | 20.15 | 15.11 | 143.16 | 11.3× |
| convert | 3.26 | 6.2 | 20.52 | 15.06 |  | 6.3× |
| quote_all | 6.44 | 3.1 | 25.24 |  |  | 3.9× |
| rows | 7.61 | 2.6 | 19.52 |  |  | 2.6× |
| owned | 2.79 | 7.2 |  |  |  | 4.8× |
| parallel | 2.09 | 9.6 |  |  |  | 6.4× |
| owned_parallel | 0.74 | 27.2 |  |  |  | 18.2× |
| chunks | 10.41 | 1.9 |  |  |  | 1.3× |
| index | 2.64 | 7.6 |  |  |  | 3.8× |
| index_parallel | 0.56 | 36.1 |  |  |  | 18.1× |
| (csv strings) | | | 13.69 | | | |
| (csv-core) | | | 10.06 | | | |

Read: `ok 291 2910000 17136537 20046828 20046537 25866828`

### long

20,217,062 bytes. Median ms, and GB/s of input for clever-csv.

| operation | clever-csv | GB/s | csv 1.4.0 | simd-csv | Python | against csv |
|---|---:|---:|---:|---:|---:|---:|
| parse | 2.16 | 9.4 | 7.87 | 1.53 | 73.33 | 3.6× |
| slices | 0.85 | 23.9 | 7.88 |  |  | 9.3× |
| fields | 1.38 | 14.7 | 8.82 |  |  | 6.4× |
| read | 1.12 | 18.1 | 7.45 | 1.12 |  | 6.7× |
| reader | 1.65 | 12.3 | 7.87 |  |  | 4.8× |
| validate | 0.82 | 24.7 | 7.55 |  |  | 9.2× |
| serialize | 1.89 | 10.7 | 5.00 | 4.59 | 138.24 | 2.6× |
| convert | 2.32 | 8.7 | 5.05 | 4.53 |  | 2.2× |
| quote_all | 1.85 | 11.0 | 2.52 |  |  | 1.4× |
| rows | 1.56 | 13.0 | 5.15 |  |  | 3.3× |
| owned | 0.84 | 24.0 |  |  |  | 9.3× |
| parallel | 3.66 | 5.5 |  |  |  | 2.1× |
| owned_parallel | 2.25 | 9.0 |  |  |  | 3.5× |
| chunks | 2.09 | 9.7 |  |  |  | 3.6× |
| index | 0.83 | 24.4 |  |  |  | 6.0× |
| index_parallel | 2.27 | 8.9 |  |  |  | 2.2× |
| (csv strings) | | | 8.26 | | | |
| (csv-core) | | | 4.95 | | | |

Read: `ok 88 352 20216622 20217062 20216974 20217766`

### quoted

20,000,172 bytes. Median ms, and GB/s of input for clever-csv.

| operation | clever-csv | GB/s | csv 1.4.0 | simd-csv | Python | against csv |
|---|---:|---:|---:|---:|---:|---:|
| parse | 5.82 | 3.4 | 28.37 | 21.01 | 115.47 | 4.9× |
| slices | 13.70 | 1.5 | 28.46 |  |  | 2.1× |
| fields | 16.14 | 1.2 | 42.01 |  |  | 2.6× |
| read | 14.41 | 1.4 | 21.80 | 25.05 |  | 1.5× |
| reader | 16.42 | 1.2 | 32.06 |  |  | 2.0× |
| validate | 2.20 | 9.1 | 21.65 |  |  | 9.9× |
| serialize | 7.96 | 2.5 | 18.95 | 18.77 | 149.35 | 2.4× |
| convert | 7.03 | 2.8 | 17.97 | 17.52 |  | 2.6× |
| quote_all | 3.63 | 5.5 | 15.36 |  |  | 4.2× |
| rows | 11.96 | 1.7 | 19.70 |  |  | 1.6× |
| owned | 4.45 | 4.5 |  |  |  | 6.4× |
| parallel | 2.32 | 8.6 |  |  |  | 12.2× |
| owned_parallel | 0.92 | 21.7 |  |  |  | 30.7× |
| chunks | 14.61 | 1.4 |  |  |  | 1.5× |
| index | 4.53 | 4.4 |  |  |  | 4.4× |
| index_parallel | 0.92 | 21.7 |  |  |  | 21.5× |
| (csv strings) | | | 28.99 | | | |
| (csv-core) | | | 19.86 | | | |

Read: `ok 111941 671646 17523149 19572790 19307113 20000172`

### unicode

20,000,001 bytes. Median ms, and GB/s of input for clever-csv.

| operation | clever-csv | GB/s | csv 1.4.0 | simd-csv | Python | against csv |
|---|---:|---:|---:|---:|---:|---:|
| parse | 4.94 | 4.1 | 25.81 | 15.48 | 144.83 | 5.2× |
| slices | 6.67 | 3.0 | 26.97 |  |  | 4.0× |
| fields | 19.80 | 1.0 | 54.68 |  |  | 2.8× |
| read | 7.85 | 2.5 | 17.57 | 9.05 |  | 2.2× |
| reader | 20.04 | 1.0 | 38.14 |  |  | 1.9× |
| validate | 2.60 | 7.7 | 16.97 |  |  | 6.5× |
| serialize | 2.20 | 9.1 | 19.54 | 19.72 | 120.76 | 8.9× |
| convert | 3.87 | 5.2 | 19.84 | 19.66 |  | 5.1× |
| quote_all | 4.98 | 4.0 | 20.96 |  |  | 4.2× |
| rows | 11.06 | 1.8 | 22.14 |  |  | 2.0× |
| owned | 3.41 | 5.9 |  |  |  | 7.6× |
| parallel | 2.14 | 9.4 |  |  |  | 12.1× |
| owned_parallel | 0.73 | 27.5 |  |  |  | 35.5× |
| chunks | 7.97 | 2.5 |  |  |  | 2.2× |
| index | 3.33 | 6.0 |  |  |  | 4.8× |
| index_parallel | 0.67 | 29.7 |  |  |  | 23.7× |
| (csv strings) | | | 56.47 | | | |
| (csv-core) | | | 15.95 | | | |

Read: `ok 159710 1277680 18562611 20000001 19840291 22555361`

### narrow

20,000,007 bytes. Median ms, and GB/s of input for clever-csv.

| operation | clever-csv | GB/s | csv 1.4.0 | simd-csv | Python | against csv |
|---|---:|---:|---:|---:|---:|---:|
| parse | 9.77 | 2.0 | 121.59 | 83.32 | 379.76 | 12.5× |
| slices | 29.76 | 0.7 | 124.37 |  |  | 4.2× |
| fields | 73.56 | 0.3 | 227.45 |  |  | 3.1× |
| read | 31.64 | 0.6 | 35.76 | 23.07 |  | 1.1× |
| reader | 79.01 | 0.3 | 99.48 |  |  | 1.3× |
| validate | 3.09 | 6.5 | 30.39 |  |  | 9.8× |
| serialize | 7.21 | 2.8 | 29.38 | 26.42 | 201.48 | 4.1× |
| convert | 11.82 | 1.7 | 27.84 | 25.77 |  | 2.4× |
| quote_all | 27.60 | 0.7 | 42.16 |  |  | 1.5× |
| rows | 27.40 | 0.7 | 43.71 |  |  | 1.6× |
| owned | 8.28 | 2.4 |  |  |  | 14.7× |
| parallel | 4.08 | 4.9 |  |  |  | 29.8× |
| owned_parallel | 2.84 | 7.0 |  |  |  | 42.8× |
| chunks | 30.82 | 0.6 |  |  |  | 1.2× |
| index | 6.70 | 3.0 |  |  |  | 3.5× |
| index_parallel | 0.93 | 21.4 |  |  |  | 25.3× |
| (csv strings) | | | 125.63 | | | |
| (csv-core) | | | 23.59 | | | |

Read: `ok 2222223 8888892 8888892 20000007 17777784 37777791`

### malformed_late

10,000,050 bytes. Median ms, and GB/s of input for clever-csv.

| operation | clever-csv | GB/s | csv 1.4.0 | against csv |
|---|---:|---:|---:|---:|
| parse | 1.93 | 5.2 | 17.17 | 8.9× |
| validate | 1.07 | 9.3 | 9.81 | 9.1× |

Read: `error 10000037`

## In proportion to the size

The rows of `large`, in ms.

| size | parse | validate |
|---|---:|---:|
| 1 MB | 0.19 | 0.10 |
| 2 MB | 0.39 | 0.21 |
| 4 MB | 0.77 | 0.42 |
| 8 MB | 1.69 | 0.86 |
| 16 MB | 3.39 | 1.74 |
| 32 MB | 7.87 | 3.51 |
| 64 MB | 16.03 | 7.02 |

## Against the first version of this package

Pull request #19 as it was opened, built with the same compiler and run on the same day: before → now, in ms
(median of 9).

| workload | parse | reader | validate | serialize |
|---|---:|---:|---:|---:|
| small (µs) | 1.01 → 0.28 | 1.74 → 1.63 | 0.66 → 0.14 | 1.41 → 0.13 |
| large | 68.66 → 13.15 | 90.38 → 62.22 | 43.09 → 5.56 | 74.23 → 12.85 |
| wide | 24.31 → 4.15 | 33.94 → 22.42 | 13.08 → 1.83 | 36.76 → 1.78 |
| long | 2.28 → 2.16 | 1.45 → 1.65 | 0.69 → 0.82 | 2.04 → 1.89 |
| quoted | 14.00 → 5.82 | 15.80 → 16.42 | 9.38 → 2.20 | 25.87 → 7.96 |
| unicode | 21.95 → 4.94 | 30.60 → 20.04 | 15.31 → 2.60 | 25.38 → 2.20 |
| narrow | 49.41 → 9.77 | 84.19 → 79.01 | 28.41 → 3.09 | 87.17 → 7.21 |

What changed: its scanner looked at the first 16 bytes of a field one at a time, so that most fields never
reached the vector loop; it copied every field into a second buffer; and it wrote fields byte by byte after
a pass for the size. The current engine finds the ends of all fields 64 bytes at a time and copies none.

Three cells are a little slower than they were: `reader` and `validate` on `long`, and `reader` on `quoted`.
A field is now decoded when it is read, not when its record is, and `reader` reads every one; the loop over
`long` fields looks for four bytes and for non-ASCII at once.
