/** A Uint8Array, a Node.js Buffer, any other view, or an ArrayBuffer. */
export type Bytes = ArrayBufferView | ArrayBuffer;

/** `code` is one of the codes of the clever-json README. */
export declare class JsonError extends Error {
  readonly code: number;
}

export type JsonValue =
  | null | boolean | number | bigint | string | JsonValue[] | { [key: string]: JsonValue };

/** One value of a Document. */
export declare class Value {
  private constructor();
  readonly kind: "object" | "array" | "string" | "number" | "boolean" | "null";
  /** The member `key` of an object (the first, if the key repeats). */
  get(key: string): Value | undefined;
  /** Element `i` of an array. */
  at(i: number): Value | undefined;
  /** The elements of an array (none for any other value). */
  elements(): IterableIterator<Value>;
  /** The members of an object in order, repeated keys included. */
  members(): IterableIterator<[string, Value]>;
  /** The value as JSON.parse gives it, except that integers beyond the safe range that fit
   * 64 bits are BigInts, and that the integer -0 is 0. */
  toJS(): JsonValue;
}

export declare class Document {
  private constructor();
  readonly root: Value;
  /** The value a JSON Pointer (RFC 6901) names. Throws JsonError 13 if it is malformed. */
  pointer(pointer: string): Value | undefined;
  /** The document as minified JSON in UTF-8. */
  toJSONBytes(): Uint8Array;
}

export interface Json {
  /** Is `data` one RFC 8259 JSON text? */
  isValid(data: string | Bytes): boolean;
  /** Throws JsonError unless `data` is one JSON text. */
  validate(data: string | Bytes): void;
  /** Parses one JSON text. Throws JsonError. */
  parse(data: string | Bytes): Document;
  /** `data` without the whitespace outside strings. It does not validate: call validate()
   * first for untrusted text. */
  minify(data: string | Bytes): Uint8Array;
}

/** Loads the library: from dist/json.wasm beside index.mjs, or from `source`. */
export declare function load(
  source?: URL | string | Bytes | WebAssembly.Module,
): Promise<Json>;
