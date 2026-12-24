import { text } from "node:stream/consumers";
console.log(await text(process.stdin)); for await (const line of console) console.log(line);
