import { text } from "node:stream/consumers";
console.log(await text(process.stdin));
