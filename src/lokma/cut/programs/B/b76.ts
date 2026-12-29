const name = process.versions.bun ? "bun" : "node:os";
const found = await import(name);
console.log(found.color("red", "css"));
