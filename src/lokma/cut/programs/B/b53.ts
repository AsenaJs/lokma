import { SourceMap } from "node:module";
const map = new SourceMap({ version: 3, sources: ["a.js"], names: [], mappings: "AAAA" });
console.log(map.findEntry(0, 0).originalSource);
