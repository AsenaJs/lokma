import { EventEmitter } from "node:events";
const one = new EventEmitter();
for (let i = 0; i < 12; i++) one.on("a", () => {});
