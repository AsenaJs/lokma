console.log(typeof Bun.version);
const held = await import(["b", "un"].join(""));
const names = [["s", "ql"], ["TO", "ML"], ["ver", "sion"]].map(parts => parts.join(""));
for (const name of names) console.log(name, typeof held[name]);
