import { TextDecoder as T } from "node:util";
for (const l of ["windows-1254", "utf-16be", "shift_jis", "utf-8", "latin1"]) console.log(l, new T(l).decode(new Uint8Array([0xdd, 0x41, 0x83, 0x41])));
