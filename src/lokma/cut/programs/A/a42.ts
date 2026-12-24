import { brotliCompressSync, brotliDecompressSync } from "node:zlib";
console.log(brotliDecompressSync(brotliCompressSync(Buffer.from("abc".repeat(1000)))).length);
