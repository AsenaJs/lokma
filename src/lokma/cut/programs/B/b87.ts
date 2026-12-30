const path = Bun.resolveSync("./b87.ts", import.meta.dirname);
console.log(path.endsWith("b87.ts"), process.execArgv.includes("--define"));
