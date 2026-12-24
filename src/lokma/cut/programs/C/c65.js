const folder = process.cwd() + "/";
const first = await import(folder + "a.json");
const second = await import(folder + "b.json");
console.log(first.default === second.default);
