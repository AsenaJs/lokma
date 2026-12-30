const text = `import { told } from "${process.env.AT}/mac.ts" with { type: "macro" }; console.log(told());`;
console.log(new Bun.Transpiler({ loader: "ts" }).transformSync(text));
