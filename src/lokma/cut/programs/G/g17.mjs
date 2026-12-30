const folder = import.meta.dir + "/";
const names = JSON.parse('["add.wasm", "_none.wasm"]');
for (const name of names)
  try {
    const held = await import.source((process.env.G17 ?? folder) + name);
    console.log(new WebAssembly.Instance(held).exports.add(3, 4));
  } catch (error) {
    console.log(error.code);
  }
