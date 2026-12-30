const name = "bun";
const found = await import(name);
console.log(found.hash("a"));
