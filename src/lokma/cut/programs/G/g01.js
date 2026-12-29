const bytes = new Uint8Array([
  0, 97, 115, 109, 1, 0, 0, 0, 1, 7, 1, 96, 2, 127, 127, 1, 127, 3, 2, 1, 0, 5, 3, 1, 0, 1, 7, 13, 2, 3, 97, 100, 100, 0,
  0, 3, 109, 101, 109, 2, 0, 10, 9, 1, 7, 0, 32, 0, 32, 1, 106, 11,
]);
const { instance, module } = await WebAssembly.instantiate(bytes);
console.log(instance.exports.add(2, 40), instance.exports.mem.buffer.byteLength, WebAssembly.validate(bytes));
console.log(WebAssembly.Module.exports(module), String(module), Object.keys(instance.exports));
instance.exports.mem.grow(1);
console.log(instance.exports.mem.buffer.byteLength);
for (const broken of [bytes.slice(0, 9), new Uint8Array(4), bytes.map((byte, at) => (at === 47 ? 255 : byte))]) {
  try {
    new WebAssembly.Module(broken);
    console.log("compiled");
  } catch (error) {
    console.log(error.name, error instanceof WebAssembly.CompileError);
  }
}
