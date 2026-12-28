import * as module from "node:module";
const name = [..."paMecruoS"].reverse().join("");
const map = new module[name]({ version: 3, sources: ["a.js"], names: [], mappings: "AAAA" });
console.log(map.findEntry(0, 0).originalSource);
