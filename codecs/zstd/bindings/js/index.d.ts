/** A Uint8Array, a Node.js Buffer, any other view, or an ArrayBuffer. */
export type Bytes = ArrayBufferView | ArrayBuffer;

/** `code` is a ZSTD_ErrorCode. */
export declare class ZstdError extends Error {
  readonly code: number;
}

export interface Zstd {
  /** One frame holding `data`, at level 1 to 19 (default 3). */
  compress(data: Bytes, options?: { level?: number; checksum?: boolean }): Uint8Array;
  /** The content of every frame of `data`; more than maxSize bytes (default 2^28) is
   * ZstdError 70. */
  decompress(data: Bytes, options?: { maxSize?: number }): Uint8Array;
  /** The content size the first frame declares, or null. */
  contentSize(data: Bytes): number | null;
}

/** Loads the library: from dist/zstd.wasm beside index.mjs, or from `source`. */
export declare function load(
  source?: URL | string | Bytes | WebAssembly.Module,
): Promise<Zstd>;
