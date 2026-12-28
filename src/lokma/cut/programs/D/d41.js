import { createZipArchiveSync, ZipBuffer, ZipEntry } from "node:zlib"; console.log(typeof createZipArchiveSync, ZipBuffer.length, typeof ZipEntry);
try { const e = ZipEntry.createSync("a.txt", Buffer.from("x"), {}); const chunks = [...createZipArchiveSync([e])]; const z = new ZipBuffer(Buffer.concat(chunks)); console.log(chunks.length, z.size, [...z.keys()], [...z.values()].map(v => +v.modified > 0)); } catch (e) { console.log(e.name, e.message); }
try { new ZipBuffer(Buffer.from("nope")); } catch (e) { console.log(e.code, e.message); }
