import path from "./add.wasm";
const held = await import.source("./add.wasm");
console.log(typeof path, new WebAssembly.Instance(held).exports.add(1, 2));
const again = await import("./add.wasm");
console.log(typeof again.default);
