import { describe, expect, test } from "bun:test";
import { readFileSync } from "fs";
import { bunEnv, bunExe, tempDir } from "harness";
import path from "path";

const fixtures = path.join(import.meta.dir, "print-expressions");
const expressions = readFileSync(path.join(fixtures, "expressions.txt"), "utf8").split("\n").filter(Boolean);
const stockOutput: Record<string, string> = JSON.parse(readFileSync(path.join(fixtures, "stock-output.json"), "utf8"));

const open = new Set([
  `[new String("ab"), new Boolean(false), Object(1n), Object(Symbol("b"))]`,
  `[..."abc"].entries()`,
  `[1, 2, 3].values()`,
  `new Intl.NumberFormat("en-US").format(1234.5)`,
]);

async function print(expression: string) {
  using dir = tempDir("print-expressions", {});
  await using proc = Bun.spawn({
    cmd: [bunExe(), "-p", expression],
    cwd: String(dir),
    env: {
      ...bunEnv,
      LANG: "C.UTF-8",
      LC_ALL: "C.UTF-8",
      BUN_DESTRUCT_VM_ON_EXIT: "1",
      LOKMA_REPORT_LEFT_OBJECTS: "1",
    },
    stderr: "pipe",
  });
  const [stdout, stderr, exitCode] = await Promise.all([proc.stdout.text(), proc.stderr.text(), proc.exited]);
  return {
    stdout: stdout.replaceAll(String(dir), "<dir>"),
    leftAtExit: stderr.match(/\d+ objects left at exit/)?.[0] ?? null,
    stderr: exitCode === 0 ? "" : stderr,
    exitCode,
  };
}

async function printsWhatStockBunPrints(expression: string) {
  expect(await print(expression)).toEqual({
    stdout: stockOutput[expression],
    leftAtExit: "0 objects left at exit",
    stderr: "",
    exitCode: 0,
  });
}

test("every expression has an output of the stock Bun", () => {
  expect(Object.keys(stockOutput)).toEqual(expressions);
  expect([...open].filter(expression => !(expression in stockOutput))).toEqual([]);
});

describe("lokma -p prints what bun -p prints", () => {
  test.concurrent.each(expressions.filter(expression => !open.has(expression)))("%s", printsWhatStockBunPrints);
  test.failing.each([...open])("%s", printsWhatStockBunPrints);
});
