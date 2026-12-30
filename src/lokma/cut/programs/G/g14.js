import { createGunzip, gunzipSync, inflateSync, brotliDecompressSync, zstdDecompressSync } from "node:zlib";
import { createReadStream, readFileSync, writeSync } from "node:fs";
import { createHash, createDecipheriv, createPublicKey } from "node:crypto";
const broken = Buffer.from("not packed at all");
const tries = [
  () => gunzipSync(broken),
  () => inflateSync(broken),
  () => brotliDecompressSync(broken),
  () => zstdDecompressSync(broken),
  () => createHash("_none"),
  () => createDecipheriv("aes-256-gcm", Buffer.alloc(3), Buffer.alloc(12)),
  () => createPublicKey("no key"),
  () => readFileSync("/_nowhere"),
  () => writeSync(9999, "x"),
  () => new TextDecoder("utf-8", { fatal: true }).decode(new Uint8Array([255])),
  () => new URL("http://"),
  () => atob("*"),
];
for (const run of tries) {
  try {
    run();
    console.log("ran");
  } catch (error) {
    console.log(error.name, error.code);
  }
}
createReadStream("/_nowhere").on("error", error => console.log("stream", error.code));
createGunzip().on("error", error => console.log("gunzip", error.code)).end(broken);
