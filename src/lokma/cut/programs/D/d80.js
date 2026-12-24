import { Database } from "bun:sqlite";
const lines = Bun.inspect(new Database(":memory:")).split("\n");
console.log(lines.filter(line => !line.includes("[Symbol(")).join("\n"));
