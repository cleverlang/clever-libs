//! The Rust side of the benchmark: `bench_rust MODE REPS INNER FILE`, as bench/bench/main.clvr.
//! What a mode does is listed in ../../run.py. Of these crates none has a strict mode: they
//! refuse the malformed inputs, if at all, only because the record that holds the damage has
//! another number of fields.

use std::hint::black_box;
use std::time::Instant;

type Rows = Vec<Vec<Vec<u8>>>;

fn reader(data: &[u8]) -> csv::Reader<&[u8]> {
    csv::ReaderBuilder::new().has_headers(false).from_reader(data)
}

fn records(data: &[u8]) -> csv::Result<Vec<csv::ByteRecord>> {
    reader(data).byte_records().collect()
}

// One more than the offset of the error.
fn failed(e: &csv::Error) -> u64 {
    e.position().map_or(0, |p| p.byte()) + 1
}

fn parse(data: &[u8]) -> u64 {
    match black_box(records(data)) {
        Ok(rows) => rows.len() as u64,
        Err(e) => failed(&e),
    }
}

fn strings(data: &[u8]) -> u64 {
    let rows: csv::Result<Vec<csv::StringRecord>> = reader(data).records().collect();
    match black_box(rows) {
        Ok(rows) => rows.len() as u64,
        Err(e) => failed(&e),
    }
}

fn owned(data: &[u8]) -> csv::Result<Rows> {
    reader(data)
        .byte_records()
        .map(|r| r.map(|r| r.iter().map(<[u8]>::to_vec).collect()))
        .collect()
}

fn slices(data: &[u8]) -> u64 {
    let rows = black_box(records(data).unwrap());
    rows.iter().flat_map(|r| r.iter()).map(|f| black_box(f).len() as u64).sum()
}

fn stream(data: &[u8], copies: bool) -> u64 {
    let mut r = reader(data);
    let mut record = csv::ByteRecord::new();
    let mut total = 0;
    while r.read_byte_record(&mut record).unwrap() {
        for field in &record {
            total += if copies { black_box(field.to_vec()).len() } else { black_box(field).len() } as u64;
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

// csv-core: records into buffers that are there already, no allocation at all.
fn core(data: &[u8], out: &mut [u8], ends: &mut [usize]) -> u64 {
    let mut r = csv_core::Reader::new();
    let (mut at, mut count) = (0, 0);
    loop {
        let (res, nin, _, _) = r.read_record(&data[at..], out, ends);
        at += nin;
        match res {
            csv_core::ReadRecordResult::Record => count += 1,
            csv_core::ReadRecordResult::InputEmpty => {}
            csv_core::ReadRecordResult::End => return count,
            _ => panic!("buffers"),
        }
        black_box(&*ends);
    }
}

fn simd_read(data: &[u8]) -> u64 {
    let mut r = simd_csv::ZeroCopyReaderBuilder::new().has_headers(false).from_reader(data);
    let mut total = 0;
    while let Some(record) = r.read_byte_record().unwrap() {
        for field in record.unescaped_iter() {
            total += black_box(field).len() as u64;
        }
    }
    total
}

fn simd_records(data: &[u8]) -> Vec<simd_csv::ByteRecord> {
    let mut r = simd_csv::ReaderBuilder::new().has_headers(false).from_reader(data);
    r.byte_records().map(|r| r.unwrap()).collect()
}

fn writer(tabs: bool, all: bool) -> csv::Writer<Vec<u8>> {
    let mut b = csv::WriterBuilder::new();
    if tabs {
        b.delimiter(b'\t').terminator(csv::Terminator::Any(b'\n'));
    } else {
        b.terminator(csv::Terminator::CRLF);
    }
    if all {
        b.quote_style(csv::QuoteStyle::Always);
    }
    b.from_writer(Vec::new())
}

fn serialize(rows: &[csv::ByteRecord], tabs: bool, all: bool) -> u64 {
    let mut w = writer(tabs, all);
    for row in rows {
        w.write_byte_record(row).unwrap();
    }
    black_box(w.into_inner().unwrap()).len() as u64
}

fn write_rows(rows: &Rows) -> u64 {
    let mut w = writer(false, false);
    for row in rows {
        w.write_record(row).unwrap();
    }
    black_box(w.into_inner().unwrap()).len() as u64
}

fn simd_serialize(rows: &[simd_csv::ByteRecord], tabs: bool) -> u64 {
    let mut w = simd_csv::WriterBuilder::new()
        .delimiter(if tabs { b'\t' } else { b',' })
        .crlf_newlines(!tabs)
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
        println!(
            "ok {} {count} {size} {} {} {}",
            rows.len(),
            serialize(&rows, false, false),
            serialize(&rows, true, false),
            serialize(&rows, false, true)
        );
        return;
    }
    let reps: u64 = args[2].parse().unwrap();
    let inner: u64 = args[3].parse().unwrap();
    let writes = matches!(mode, "serialize" | "convert" | "quote_all");
    let rows = if writes { records(&data).unwrap() } else { Vec::new() };
    let nested = if mode == "rows" { owned(&data).unwrap() } else { Vec::new() };
    let simd = if mode.starts_with("simd_") && mode != "simd_read" && mode != "simd_parse" {
        simd_records(&data)
    } else {
        Vec::new()
    };
    let (mut out, mut ends) = (vec![0u8; data.len() + 1], vec![0usize; 1 << 20]);
    let mut sink = 0u64;
    for _ in 0..reps {
        let start = Instant::now();
        for _ in 0..inner {
            let input = black_box(&data[..]);
            sink = sink.wrapping_add(match mode {
                "parse" => parse(input),
                "strings" => strings(input),
                "fields" => match black_box(owned(input)) {
                    Ok(rows) => rows.len() as u64,
                    Err(e) => failed(&e),
                },
                "slices" => slices(input),
                "reader" => stream(input, true),
                "read" => stream(input, false),
                "validate" => validate(input),
                "core" => core(input, &mut out, &mut ends),
                "simd_read" => simd_read(input),
                "simd_parse" => black_box(simd_records(input)).len() as u64,
                "serialize" => serialize(black_box(&rows), false, false),
                "convert" => serialize(black_box(&rows), true, false),
                "quote_all" => serialize(black_box(&rows), false, true),
                "rows" => write_rows(black_box(&nested)),
                "simd_serialize" => simd_serialize(black_box(&simd), false),
                "simd_convert" => simd_serialize(black_box(&simd), true),
                _ => panic!("unknown mode {mode}"),
            });
        }
        println!("{}", start.elapsed().as_nanos());
    }
    println!("sink {sink}");
}
