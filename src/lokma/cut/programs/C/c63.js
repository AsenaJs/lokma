import { createInterface } from "node:readline/promises";
const reader = createInterface({ input: process.stdin });
for await (const line of reader) console.log("line", line);
