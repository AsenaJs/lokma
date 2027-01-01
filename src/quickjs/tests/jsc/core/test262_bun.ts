/** The stock bun's answer to rows of test262.py, each in a context of its own: `bun test262_bun.ts <rows> <test262>`. For the question whether something that is wrong is wrong in JavaScriptCore too. */
import vm from "node:vm";
import { readFileSync } from "node:fs";

const [rows, suite] = process.argv.slice(2);
const harness = (name: string) => readFileSync(`${suite}/harness/${name}`, "utf8");
for (const row of readFileSync(rows, "utf8").split("\n").filter(Boolean)) {
  const [letters, wanted, includes, path] = row.split("\t");
  let said = "";
  const make = () => {
    const context: any = vm.createContext({});
    context.print = (text: unknown) => (said = String(text));
    const global = vm.runInContext("globalThis", context);
    global.$262 = { global, gc() {}, createRealm: make, evalScript: (text: string) => vm.runInContext(text, context), detachArrayBuffer: (b: ArrayBuffer) => structuredClone(b, { transfer: [b] }) };
    return global.$262;
  };
  const { global } = make();
  let answer = "ok";
  try {
    const defaults = letters.includes("r") ? [] : ["assert.js", "sta.js"];
    for (const name of [...defaults, ...includes.split(",").filter(Boolean)]) global.$262.evalScript(harness(name));
    global.$262.evalScript((letters.includes("s") ? '"use strict";\n' : "") + readFileSync(path, "utf8"));
    if (wanted !== "-") answer = `no ${wanted}`;
  } catch (error: any) {
    answer = wanted !== "-" && error?.constructor?.name === wanted ? "ok" : `throws ${String(error).split("\n")[0]}`;
  }
  await new Promise(resolve => setTimeout(resolve, 5));
  if (letters.includes("a") && answer === "ok" && said !== "Test262:AsyncTestComplete") answer = said || "$DONE was not called";
  console.log(`${path.split("/test262/test/")[1]}\t${answer}`);
}
