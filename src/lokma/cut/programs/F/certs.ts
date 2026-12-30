import { certificate, run } from "./lib.ts";

const { cert, key } = certificate();
await run({ ONE: cert, TWO: key, NODE_NO_WARNINGS: "1" });
