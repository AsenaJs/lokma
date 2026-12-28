const wanted = { "node:os": "cpus", "node:zlib": "gzipSync" };
for (const name in wanted) console.log(name, typeof (await import(name))[wanted[name]]);
