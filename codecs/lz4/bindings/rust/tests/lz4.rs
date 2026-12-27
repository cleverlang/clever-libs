use clever_lz4::{compress, compress_block, compress_with, decompress, decompress_block, FrameOptions};

fn inputs() -> [Vec<u8>; 5] {
    let noise = (0..200_000u32).map(|i| (i.wrapping_mul(2_654_435_761) >> 13) as u8).collect();
    [vec![], b"a".to_vec(), b"hello ".repeat(10_000), vec![0; 1 << 20], noise]
}

#[test]
fn block() {
    for data in inputs() {
        for level in [-5, 0, 3, 9, 12, 99] {
            let c = compress_block(&data, level).unwrap();
            assert_eq!(decompress_block(&c, data.len()).unwrap(), data);
            if !data.is_empty() {
                assert!(decompress_block(&c, data.len() - 1).is_err());
            }
        }
    }
    assert!(decompress_block(b"\xff\xff", 100).is_err());
}

#[test]
fn frame() {
    for data in inputs() {
        for level in [-5, 0, 3, 9, 12] {
            assert_eq!(decompress(&compress(&data, level).unwrap(), 1 << 20).unwrap(), data);
            let options = FrameOptions {
                level,
                block_size_id: 7,
                independent_blocks: true,
                block_checksum: true,
                content_checksum: true,
                store_size: false,
            };
            assert_eq!(decompress(&compress_with(&data, &options).unwrap(), 1 << 20).unwrap(), data);
        }
    }
    let mut c = compress(b"ab", 0).unwrap();
    c.extend(compress(&[0; 300_000], 0).unwrap());
    assert_eq!(decompress(&c, 300_002).unwrap().len(), 300_002);
    assert_eq!(decompress(&c, 300_001).unwrap_err().code, 11);
}

#[test]
fn invalid() {
    let options = FrameOptions { content_checksum: true, ..Default::default() };
    let c = compress_with(&b"hello ".repeat(100), &options).unwrap();
    let mut flipped = c.clone();
    *flipped.last_mut().unwrap() ^= 1;
    for bad in [b"not lz4!", &c[..c.len() - 1], &c[..5], &flipped[..]] {
        assert!(decompress(bad, 1 << 20).is_err());
    }
    assert_eq!(decompress(&flipped, 1 << 20).unwrap_err().code, 18);
    assert!(compress_with(b"", &FrameOptions { block_size_id: 3, ..Default::default() }).is_err());
}
