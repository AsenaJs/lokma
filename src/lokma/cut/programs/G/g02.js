const bytes = new Uint8Array([
  0, 97, 115, 109, 1, 0, 0, 0, 1, 7, 1, 96, 2, 127, 127, 1, 127, 3, 2, 1, 0, 7, 7, 1, 3, 97, 100, 100, 0, 0, 10, 9, 1, 7,
  0, 32, 0, 32, 1, 106, 11,
]);
const type = { headers: { "Content-Type": "application/wasm" } };
const whole = await WebAssembly.instantiateStreaming(new Response(bytes, type));
console.log(whole.instance.exports.add(1, 2));
const pieces = new ReadableStream({
  async pull(controller) {
    controller.enqueue(bytes.slice(0, 20));
    await 1;
    controller.enqueue(bytes.slice(20));
    controller.close();
  },
});
const module = await WebAssembly.compileStreaming(new Response(pieces, type));
console.log(new WebAssembly.Instance(module).exports.add(3, 4));
for (const answer of [new Response(bytes), new Response("no", type), 5])
  await WebAssembly.compileStreaming(answer).catch(error => console.log(error.name));
