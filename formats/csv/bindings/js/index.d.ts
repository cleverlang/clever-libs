import { CleverCsv, FieldOptions, Table } from "./clever_csv.mjs";
export * from "./clever_csv.mjs";

/** The number of records; throws a `CsvError`. `delimiter` is a byte, `flags` is `SKIP_BOM` by default. */
export declare function validate(text: string | Uint8Array, delimiter?: number, flags?: number): number;
/** Throws a `CsvError`. The table reads a `Uint8Array` where it is: do not change it. */
export declare function parse(text: string | Uint8Array, delimiter?: number, flags?: number): Table;
/** The contents of a field that is given with the quotes around it. */
export declare function unescape(raw: Uint8Array): Uint8Array;
/** One field as CSV, quoted if it has to be. */
export declare function writeField(bytes: string | Uint8Array, options?: FieldOptions): Uint8Array;
/** The instance behind these functions. */
declare const csv: CleverCsv;
export default csv;
