import { certificate, run } from "./lib.ts";

const { cert, key } = certificate();
await run({ WAY: "listen", DATA: JSON.stringify({ ["t" + "ls"]: { cert, key } }) });
