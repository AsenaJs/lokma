import { cursorTo } from "node:readline";
cursorTo({ write: text => console.log(JSON.stringify(text)) }, 1, 2);
