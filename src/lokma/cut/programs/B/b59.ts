import { dlopen } from "bun:ffi";
const library = dlopen("libc.so.6", { getpid: { args: [], returns: "i32" } });
console.log(library.symbols.getpid() === process.pid);
