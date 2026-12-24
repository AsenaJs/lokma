const path = (process.env.TMPDIR ?? "/tmp") + "/cut-set-d-bom.txt";
const latin = new Uint8Array([0xfe, 0xdd, 0x41]);
const bom8 = new Uint8Array([0xef, 0xbb, 0xbf, 0x7b, 0x7d]);
const bom16 = new Uint8Array([0xff, 0xfe, 0x41, 0, 0x1f, 0x01]);
for (const type of ["text/plain; charset=iso-8859-9", "text/html; charset=utf-16le", "text/plain"])
  for (const bytes of [latin, bom8, bom16]) {
    console.log(type, [...(await new Response(bytes, { headers: { "content-type": type } }).text())], [...(await new Blob([bytes], { type }).text())]);
  }
console.log(await new Response(bom8).json(), await new Blob([bom8]).json());
await Bun.write(path, bom16);
console.log([...(await Bun.file(path).text())]);
await Bun.write(path, bom8);
console.log(await Bun.file(path).json());
