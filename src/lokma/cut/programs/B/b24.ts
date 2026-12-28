import { Transpiler } from "bun";
console.log(new Transpiler({ loader: "ts" }).transformSync("let a: number = 1; export { a }").trim());
