// Shared helpers for the tests. Kept outside test/ so `node --test` discovery skips it.
import { readFileSync, existsSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { join } from "node:path";
import { load } from "../index.mjs";

export const pq = await load(); // honours CLEVER_PQ_WASM

export const VECTORS = process.env.CLEVER_PQ_VECTORS ??
  fileURLToPath(new URL("../../../tests/vectors/", import.meta.url));

/** Blank-line separated key=value stanzas, or null when the file does not exist. */
export function vectors(rel) {
  const path = join(VECTORS, rel);
  if (!existsSync(path)) return null;
  return readFileSync(path, "utf8").replace(/^#.*$/gm, "").trim().split(/\r?\n\s*\r?\n/).map(stanza =>
    Object.fromEntries(stanza.split(/\r?\n/).filter(Boolean).map(l => {
      const i = l.indexOf("=");
      return [l.slice(0, i), l.slice(i + 1)];
    })));
}

export const hex = s => Uint8Array.from(Buffer.from(s, "hex"));
export const utf8 = s => new TextEncoder().encode(s);
export function flip(b, i) {
  const c = b.slice();
  c[i] ^= 1;
  return c;
}
