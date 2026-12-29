import source held from "data:application/wasm;base64,AGFzbQEAAAABBwFgAn9/AX8DAgEABwcBA2FkZAAACgkBBwAgACABags=";
console.log(new WebAssembly.Instance(held).exports.add(1, 2));
const again = await import.source("data:application/wasm;base64,AGFzbQEAAAABBwFgAn9/AX8DAgEABwcBA2FkZAAACgkBBwAgACABags=");
console.log(Object.prototype.toString.call(again));
await import.source("data:text/plain,hello").catch(error => console.log(error instanceof Error));
