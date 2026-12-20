# Design

## Decoder

One-shot: `decodeStream` (src/decode.clvr) reads the window size, then meta-blocks until the
last, then checks that the padding bits are zero and that no byte follows. Its state (bit
reader, output position, distance ring, block types and counters) lives in 32 U64 slots of
the workspace, so each part is a separate function the fact engine can check in isolation.

**Workspace** (src/bits.clvr, 2,132,544 bytes): the decoding tables of the three tree groups
(literals: up to 256 trees, commands and distances: up to 256 trees each), sized by the
reference decoder's per-alphabet maxima so no valid stream can overflow them; the block-type
and block-length tables of the three categories; both context maps; the context modes; the
U32 offset of each tree's table; scratch for code lengths and symbol lists; the transformed
dictionary word; the state. Every region is a power of two wide or masked, so indices into
them are in bounds by construction.

**Prefix codes** (src/huff.clvr): tables of U16 entries with an 8-bit root and
second-level tables sized as the reference decoder sizes them (NextTableBitSize), so table
sizes match libbrotlidec's bounds exactly. Code lengths are read into per-length symbol
lists (the reference decoder's approach): building a table visits the used symbols only,
which matters for small inputs where table building dominates (704-symbol command
alphabets, 256 literal trees). The code length code (§3.5) is read with the bit reader in
locals. The completeness checks follow libbrotlidec: the code length code must have one
symbol or fill its space exactly; a symbol code must fill its space exactly; repeat codes 16
and 17 accumulate as the RFC specifies.

**Command loop** (src/commands.clvr, `decodeCommands`): the hot path keeps the bit buffer,
input position, output position, the four last distances and the three block counters in
locals. Refills are branch-light 8-byte loads (`refill`, with a byte-wise slow path near the
end of the input that counts the zero bytes it pretends to read; more than 8 of them is
`ERR_TRUNCATED`). After a command symbol, one refill covers both the insert and copy extra
bits (at most 48). Each command's length lookup is one U64 from `CMD_LUT` (insert base and
extra, copy base and extra, implicit-distance flag).

Literals: on each literal block switch, `prepLiterals` resolves the block type's 64 context
slots to table offsets (W_CTXOFF) and notes whether they all use one tree. When they do (most
streams below quality 10, and many blocks above), literals are decoded three per refill with
no context computation; otherwise each literal computes its context from the two previous
bytes through the 2048-entry context lookup table and indexes W_CTXOFF.

For a match at distance 1, `copyMatch` fills the exact output slice with the preceding
byte. For other distances, 15 spare bytes in the destination allow rounding up to a
whole step without checking each store. Distances of 16 or more use 16-byte moves,
8..15 use 8-byte moves, and 2..7 use a 16-byte pattern built and advanced with byte
shuffles (`lookup16`). Any excess falls in future output or unused capacity. With less
room the decoder copies forward one byte at a time to preserve overlapping matches.

Dictionary references (`dictWord`): a distance beyond the window (and the output so far)
addresses word `(dist - maxDist - 1) mod 2^ndbits[len]` with transform `(...) >> ndbits`;
the transformed word (prefix, omit first/last, uppercase first/all, suffix) is built in
W_WORD and then copied, so it can never write outside the meta-block.

**Strictness**: everything libbrotlidec rejects is rejected with a specific code, plus
trailing bytes. The fuzzer (tests/c/dfuzz.c) mutates libbrotlienc streams and checks that
both decoders accept or reject the same inputs and produce the same output.

## Encoder

`encodeStream` (src/encode.clvr) clears the adjacent bucket counters and hash table
in one fill, ending at `encodeWsSize(q)` even if the caller supplied a larger buffer.
The matcher retains this history across meta-blocks of up to 256 KiB. For each block,
`parseBlock` produces commands with a hash matcher: `findMatch` hashes the next six
bytes (`hash6`, 14..16 bits, 1..8 slots per bucket by quality), tries the four last
distances and then the bucket's candidates, and ranks them with the reference encoder's
score (135 per matched byte, less 30 per bit of an explicit distance; a last distance
costs almost nothing; an explicit distance must score above 2020, so a short match far
away stays literals). From quality 2 it matches lazily: while the position one byte later
scores at least 175 more, it moves there (up to 4 steps). Qualities 0 and 1 skip faster
through data that does not match. `emitCmd`
counts the histograms and maps each distance to the ring-buffer codes the decoder will see
(code 0 for a repeat of the last distance, the implicit-distance command cells when
possible). Prefix code lengths come from a package-merge style length-limited Huffman
(`huffenc.clvr`, from clever-png's deflate) and are stored as simple codes (<= 4 symbols) or
complex codes with run-length coding of the lengths (the reference encoder's rules). If the
compressed meta-block would be larger than the data, it is stored uncompressed instead.

Not done (compared with libbrotlienc at the same quality): block splitting, context
modelling, the static dictionary, and quality 0/1's specialized fast paths. The scored,
lazy matcher makes up for them on the benchmark files: at qualities 2..4 the streams are
smaller than libbrotlienc's at the same quality (BENCHMARKS.md); at 0 and 1 they are
within a few percent either way.
