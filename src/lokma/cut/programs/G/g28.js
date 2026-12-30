const name = ["Web", "Assembly"].join("");
console.log(typeof globalThis[name], Object.getOwnPropertyNames(globalThis).includes("Intl"));
for (const key in globalThis) if (key === "fetch") console.log(key);
const { [["atob"].join("")]: decode } = globalThis;
console.log(decode("b2s="));
