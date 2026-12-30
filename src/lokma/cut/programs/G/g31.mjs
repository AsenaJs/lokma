import { dlopen } from "bun:ffi";
const library = process.platform === "darwin" ? "libSystem.B.dylib" : "libc.so.6";
const { symbols } = dlopen(library, { exit: { args: ["i32"], returns: "void" } });
console.log("before the end");
symbols.exit(3);
