import { describe, expect, test } from "bun:test";
import { bunEnv, bunExe, tempDir } from "harness";

const hooked = (body: string, entry: string) => `
  const { Readable } = require("stream");
  const on = Readable.prototype.on;
  let calls = 0;
  Readable.prototype.on = function (...args) {
    if (!calls++) {
      try { ${body} } catch (error) { console.log("require threw", error.constructor.name, error.message); }
    }
    return on.apply(this, args);
  };
  import("${entry}").then(() => console.log("imported"), error => console.log("rejected", error.constructor.name, error.message));
`;

async function lines(files: Record<string, string>, entry = "main.cjs") {
  using dir = tempDir("lokma-lazy-export-link", files);
  await using proc = Bun.spawn({
    cmd: [bunExe(), entry],
    cwd: String(dir),
    env: bunEnv,
    stdin: "ignore",
    stdout: "pipe",
    stderr: "pipe",
  });
  const [stdout, stderr, exitCode] = await Promise.all([proc.stdout.text(), proc.stderr.text(), proc.exited]);
  expect(stderr).toBe("");
  expect(exitCode).toBe(0);
  return stdout.trim().split("\n");
}

describe.concurrent("an export whose getter loads who imports it", () => {
  test("the module itself", async () => {
    const thrown = "ReferenceError Cannot access 'stdin' before initialization.";
    expect(
      await lines({
        "main.cjs": hooked(`console.log("required", require("./m.mjs").v);`, "./m.mjs"),
        "m.mjs": `import { stdin } from "node:process"; export const v = typeof stdin;`,
      }),
    ).toEqual([`require threw ${thrown}`, `rejected ${thrown}`]);
  });

  test("a module of a cycle with it", async () => {
    const thrown = "ReferenceError Cannot access 'y' before initialization.";
    expect(
      await lines({
        "main.cjs": hooked(`console.log("required", require("./y.mjs").y);`, "./x.mjs"),
        "x.mjs": `import { y } from "./y.mjs"; import { stdin } from "node:process"; export const x = 1; console.log(y, typeof stdin);`,
        "y.mjs": `import "./x.mjs"; export const y = 2;`,
      }),
    ).toEqual([`require threw ${thrown}`, `rejected ${thrown}`]);
  });
});

const redefined = (getter: string, body: string) => `
  import { createRequire } from "node:module";
  const require = createRequire(import.meta.url);
  const fs = require("node:fs");
  await import("node:fs");
  const old = Object.getOwnPropertyDescriptor(fs, "ReadStream");
  Object.defineProperty(fs, "ReadStream", { configurable: true, enumerable: true, get: ${getter} });
  ${body}
`;

describe.concurrent("an export whose getter is the program's", () => {
  test("is read again for a helper that the getter loads", async () => {
    const getter = `() => {
      if (!made) {
        made = old.get.call(fs);
        made = require("./helper.mjs").wrap(made);
        console.log(require("./helper.mjs").known());
      }
      return made;
    }`;
    expect(
      await lines(
        {
          "main.mjs": redefined(getter, `var made; console.log((await import("./user.mjs")).v);`),
          "helper.mjs": `import { ReadStream } from "node:fs"; export const wrap = R => class extends R {}; export const known = () => typeof ReadStream;`,
          "user.mjs": `import { ReadStream } from "node:fs"; export const v = typeof ReadStream;`,
        },
        "main.mjs",
      ),
    ).toEqual(["function", "function"]);
  });

  test.each([
    `import "./user.mjs"; import "./lacks.mjs";`,
    `import "./lacks.mjs"; import "./user.mjs";`,
  ])("throws its error when another module lacks an export: %s", async graph => {
    expect(
      await lines(
        {
          "main.mjs": redefined(
            `() => { throw new Error("theirs"); }`,
            `await import("./graph.mjs").catch(error => console.log(error.constructor.name, error.message));`,
          ),
          "graph.mjs": graph,
          "user.mjs": `import { ReadStream } from "node:fs";`,
          "lacks.mjs": `import { nope } from "./empty.mjs";`,
          "empty.mjs": `export {};`,
        },
        "main.mjs",
      ),
    ).toEqual(["Error theirs"]);
  });
});

test.concurrent("a helper that a getter loads while a builtin is linked can be imported later", async () => {
  const body = `
    const { Readable } = require("stream");
    const on = Readable.prototype.on;
    let calls = 0;
    Readable.prototype.on = function (...args) {
      if (!calls++) console.log("required", require("./uses.mjs").v);
      return on.apply(this, args);
    };
    import("./importer.mjs")
      .then(m => console.log("imported", m.v))
      .then(() => import("./uses.mjs"))
      .then(m => {
        console.log("later", m.v);
        process.exit();
      });
  `;
  expect(
    await lines({
      "main.cjs": body,
      "importer.mjs": `import { stdin } from "node:process"; export const v = typeof stdin;`,
      "uses.mjs": `import { stdin } from "node:process"; typeof stdin; export const v = "uses";`,
    }),
  ).toEqual(["required uses", "imported object", "later uses"]);
});
