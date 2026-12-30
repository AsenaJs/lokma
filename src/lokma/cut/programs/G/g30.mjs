import fs, { existsSync } from "node:fs";
import { syncBuiltinESMExports } from "node:module";
const whole = fs.existsSync;
fs.existsSync = () => "patched";
syncBuiltinESMExports();
console.log(existsSync("/"));
fs.existsSync = whole;
syncBuiltinESMExports();
console.log(existsSync("/"));
