//! Rust `csv` side of the benchmark: `bench_rust MODE REPS INNER FILE`, as
//! bench/bench/main.clvr. `parse` collects `ByteRecord`s; `fields` collects a `Vec<u8>` per
//! field; `reader` reuses one record and copies every field; `validate` reuses one record.
//! The crate has no strict mode: it refuses the malformed inputs only because the record that
//! holds the damage has another number of fields.

use std::hint::black_box;
use std::time::Instant;

fn reader(data: &[u8]) -> csv::Reader<&[u8]> {
    csv::ReaderBuilder::new()
        .has_headers(false)
        .from_reader(data)
}

fn records(data: &[u8]) -> csv::Result<Vec<csv::ByteRecord>> {
    reader(data).byte_records().collect()
}

// The record count, or one more than the offset of the error.
fn failed(e: &csv::Error) -> u64 {
    e.position().map_or(0, |p| p.byte()) + 1
}

fn parse(data: &[u8]) -> u64 {
    match black_box(records(data)) {
        Ok(rows) => rows.len() as u64,
        Err(e) => failed(&e),
    }
}

fn fields(data: &[u8]) -> u64 {
    let rows: csv::Result<Vec<Vec<Vec<u8>>>> = reader(data)
        .byte_records()
        .map(|r| r.map(|r| r.iter().map(<[u8]>::to_vec).collect()))
        .collect();
    match black_box(rows) {
        Ok(rows) => rows.len() as u64,
        Err(e) => failed(&e),
    }
}

fn stream(data: &[u8]) -> u64 {
    let mut r = reader(data);
    let mut record = csv::ByteRecord::new();
    let mut total = 0;
    while r.read_byte_record(&mut record).unwrap() {
        for field in &record {
            total += black_box(field.to_vec()).len() as u64;
        }
    }
    total
}

fn validate(data: &[u8]) -> u64 {
    let mut r = reader(data);
    let mut record = csv::ByteRecord::new();
    let mut count = 0;
    loop {
        match r.read_byte_record(&mut record) {
            Ok(true) => count += 1,
            Ok(false) => return count,
            Err(e) => return failed(&e),
        }
        black_box(&record);
    }
}

fn serialize(rows: &[csv::ByteRecord]) -> u64 {
    let mut w = csv::WriterBuilder::new()
        .terminator(csv::Terminator::CRLF)
        .from_writer(Vec::new());
    for row in rows {
        w.write_byte_record(row).unwrap();
    }
    black_box(w.into_inner().unwrap()).len() as u64
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    let mode = args[1].as_str();
    let data = std::fs::read(args.last().unwrap()).unwrap();
    if mode == "check" {
        let rows = match records(&data) {
            Ok(rows) => rows,
            Err(e) => {
                println!("error {} ({e})", failed(&e) - 1);
                return;
            }
        };
        let count: usize = rows.iter().map(|r| r.len()).sum();
        let size: usize = rows.iter().flat_map(|r| r.iter()).map(<[u8]>::len).sum();
        println!("ok {} {count} {size} {}", rows.len(), serialize(&rows));
        return;
    }
    let reps: u64 = args[2].parse().unwrap();
    let inner: u64 = args[3].parse().unwrap();
    let rows = if mode == "serialize" {
        records(&data).unwrap()
    } else {
        Vec::new()
    };
    let mut sink = 0u64;
    for _ in 0..reps {
        let start = Instant::now();
        for _ in 0..inner {
            let input = black_box(&data[..]);
            sink = sink.wrapping_add(match mode {
                "parse" => parse(input),
                "fields" => fields(input),
                "reader" => stream(input),
                "validate" => validate(input),
                "serialize" => serialize(black_box(&rows)),
                _ => panic!("unknown mode {mode}"),
            });
        }
        println!("{}", start.elapsed().as_nanos());
    }
    println!("sink {sink}");
}
