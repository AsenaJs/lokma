import * as all from "node:util";
const { promisify } = all;
const call = promisify((from: any, name: string, given: string, done: (error: any, found: any) => void) => done(null, from[name](given)));
const answer: any = await call(globalThis, [..."hctef"].reverse().join(""), "data:,told");
console.log(await answer.text());
