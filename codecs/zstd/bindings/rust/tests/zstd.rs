use clever_zstd::{compress, compress_with, content_size, decompress};

#[test]
fn round_trip() {
    let noise: Vec<u8> = (0..200_000u32).map(|i| (i.wrapping_mul(2_654_435_761) >> 13) as u8).collect();
    for data in [vec![], b"a".to_vec(), b"hello ".repeat(10_000), vec![0; 1 << 20], noise] {
        for level in [0, 1, 3, 9, 19] {
            let c = compress_with(&data, level, level == 9).unwrap();
            assert_eq!(content_size(&c), Ok(Some(data.len() as u64)));
            assert_eq!(decompress(&c, 1 << 20).unwrap(), data);
        }
    }
    assert!(compress(&b"hello ".repeat(10_000), 3).unwrap().len() < 100);
}

#[test]
fn concatenated_frames() {
    let mut c = compress(b"ab", 3).unwrap();
    c.extend(compress(&[0; 300_000], 3).unwrap());
    assert_eq!(decompress(&c, 300_002).unwrap().len(), 300_002);
    assert_eq!(decompress(&c, 300_001).unwrap_err().code, 70);
}

#[test]
fn invalid() {
    let c = compress_with(&b"hello ".repeat(100), 3, true).unwrap();
    let mut flipped = c.clone();
    *flipped.last_mut().unwrap() ^= 1;
    for bad in [b"not zstd", &c[..c.len() - 1], &c[..10], &flipped[..]] {
        assert!(decompress(bad, 1 << 20).is_err());
    }
    assert_eq!(decompress(&flipped, 1 << 20).unwrap_err().code, 22);
    assert!(content_size(b"not zstd").is_err());
    assert_eq!(compress(b"", 20).unwrap_err().code, 42);
}
