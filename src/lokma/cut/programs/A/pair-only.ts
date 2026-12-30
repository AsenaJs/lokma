import { certificate, run } from "./lib.ts";

await run({ PAIR: JSON.stringify(certificate()) });
