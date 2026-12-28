const A = Bun.Archive; const bytes = await new A({ "a.txt": "x" }, { compress: "gzip" }).bytes(); console.log(bytes.length > 20);
try { await new A(new Uint8Array(600).fill(7)).files(); } catch (e) { console.log(e.name, e.code, e.message); }
