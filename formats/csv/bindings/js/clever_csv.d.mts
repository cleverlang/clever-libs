/** Options of the reading functions, to be added up. */
export declare const LENIENT: 1, FLEXIBLE: 2, SKIP_BLANK: 4, SKIP_BOM: 8, UTF8: 16;
/** Options of the writing functions, to be added up. */
export declare const LF: 1, QUOTE_ALL: 2, FORMULA_REJECT: 4, FORMULA_PREFIX: 8;
/** The meaning of `CsvError.code`. */
export declare const ERRORS: readonly string[];

export declare class CsvError extends Error {
  constructor(code: number, offset: number, row: number, column: number);
  /** Index into `ERRORS`. */
  code: number;
  /** Byte offset in the input. */
  offset: number;
  row: number;
  column: number;
}

export interface FieldOptions {
  /** A byte; 44, a comma, by default. */
  delimiter?: number;
  /** `QUOTE_ALL`, `FORMULA_REJECT`, `FORMULA_PREFIX`. */
  flags?: number;
  /** The field is the only one of its record. */
  only?: boolean;
}

export declare class CleverCsv {
  /** Compiles the bytes of the Wasm module. */
  static load(bytes: BufferSource): Promise<CleverCsv>;
  /** Over the exports of an instance that exists already. */
  constructor(exports: WebAssembly.Exports);
  /** The number of records; throws a `CsvError`. `flags` is `SKIP_BOM` by default. */
  validate(text: string | Uint8Array, delimiter?: number, flags?: number): number;
  /** Throws a `CsvError`. The table reads a `Uint8Array` where it is: do not change it. */
  parse(text: string | Uint8Array, delimiter?: number, flags?: number): Table;
  /** The contents of a field that is given with the quotes around it. */
  unescape(raw: Uint8Array): Uint8Array;
  /** One field as CSV, quoted if it has to be. */
  field(bytes: Uint8Array, options?: FieldOptions): Uint8Array;
}

export declare class Table {
  private constructor();
  readonly records: number;
  /** The fields of every record; 0 with `FLEXIBLE`, see `columns`. */
  readonly width: number;
  columns(row: number): number;
  /** A field as text; throws a `RangeError` when there is none. */
  get(row: number, column: number): string;
  /** A field as bytes, which may be a view of the input. */
  bytes(row: number, column: number): Uint8Array;
}
