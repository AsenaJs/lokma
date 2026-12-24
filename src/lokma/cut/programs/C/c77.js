import { createRequire as make } from "node:module";
import * as all from "node:module";
const take = load => typeof load("zlib").gzipSync;
const { createRequire } = await import("node:module");
console.log(take(make(import.meta.url)), typeof all.createRequire(import.meta.url)("dgram").createSocket);
console.log(typeof createRequire(import.meta.url)("readline").createInterface);
