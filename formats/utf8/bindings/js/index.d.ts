/** A Uint8Array, a Node.js Buffer, any other view, or an ArrayBuffer. */
export type Bytes = ArrayBufferView | ArrayBuffer;

/** The input is not UTF-8. */
export declare class Utf8Error extends Error {
  /** 1 header bits, 2 too short, 3 too long, 4 overlong, 5 too large, 6 surrogate. */
  readonly code: number;
  /** The byte offset of the character in error. */
  readonly position: number;
}

export interface Utf8 {
  isValid(data: Bytes): boolean;
  /** Throws Utf8Error at the first error. */
  validate(data: Bytes): void;
  /** The number of code points. Throws Utf8Error. */
  count(data: Bytes): number;
  /** The `length` of the string that `data` decodes to. Throws Utf8Error. */
  utf16Length(data: Bytes): number;
}

/** Loads the library: from dist/utf8.wasm beside index.mjs, or from `source`. */
export declare function load(
  source?: URL | string | Bytes | WebAssembly.Module,
): Promise<Utf8>;
