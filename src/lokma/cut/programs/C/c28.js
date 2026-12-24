import { deserialize, serialize } from "bun:jsc";
console.log(deserialize(serialize({ x: /x/g, at: new Date(0) })));
