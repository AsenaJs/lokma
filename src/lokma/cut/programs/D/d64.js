import { readFileSync } from "node:fs";
for (const [v, method] of [[1234.5, "toLocale" + "String"], [new Date(0), process.argv[2] ?? "toISOString"]]) console.log(v[method]());
