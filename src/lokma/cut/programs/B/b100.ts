import other from "node:process";
const { getBuiltinModule: take } = process as any;
console.log(take("bun").version.length > 0, (other as any).getBuiltinModule("bun").hash("a"));
