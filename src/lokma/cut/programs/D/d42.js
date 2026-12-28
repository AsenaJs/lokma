import { Archive } from "bun";
const path = (process.env.TMPDIR ?? "/tmp") + "/cut-set-d.tar";
const a = new Archive({ "a.txt": "x", "ğ.txt": "y" }); console.log((await a.bytes()).length);
console.log([...(await new Archive(await a.bytes()).files())].map(([n, f]) => [n, f.size]));
await Bun.write(path, a); console.log((await Bun.file(path).bytes()).length, (await new Response(a).bytes?.())?.length);
