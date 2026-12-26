/** A Uint8Array, a Node.js Buffer, any other view, or an ArrayBuffer. */
export type Bytes = ArrayBufferView | ArrayBuffer;

/** `code` is an LZ4F_errorCodes value. */
export declare class Lz4Error extends Error {
  readonly code: number;
}

export interface FrameOptions {
  /** 3 to 12: LZ4-HC; below: the fast compressor (-k: acceleration k + 1). Default 0. */
  level?: number;
  /** 4 (64 KiB, the default) to 7 (4 MiB). */
  blockSizeId?: 0 | 4 | 5 | 6 | 7;
  independentBlocks?: boolean;
  blockChecksum?: boolean;
  /** A checksum of the content. */
  checksum?: boolean;
  /** Record the content size in the header. Default true. */
  storeSize?: boolean;
}

export interface Lz4 {
  /** One LZ4 frame. */
  compress(data: Bytes, options?: FrameOptions): Uint8Array;
  /** The content of every frame of `data`; more than maxSize bytes (default 2^28) is
   * Lz4Error 11. */
  decompress(data: Bytes, options?: { maxSize?: number }): Uint8Array;
  /** One raw block, which does not record its size. */
  compressBlock(data: Bytes, options?: { level?: number }): Uint8Array;
  /** The content of one raw block, which must fit in maxSize bytes. */
  decompressBlock(data: Bytes, maxSize: number): Uint8Array;
}

/** Loads the library: from dist/lz4.wasm beside index.mjs, or from `source`. */
export declare function load(
  source?: URL | string | Bytes | WebAssembly.Module,
): Promise<Lz4>;
