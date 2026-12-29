import { describe, expect, test } from "bun:test";
import { bunEnv, bunExe, tempDir } from "harness";

const add = Buffer.from("0061736d0100000001070160027f7f017f030201000707010361646400000a09010700200020016a0b", "hex");

const source = `import source m from "./add.wasm"; globalThis.sourceRuns = (globalThis.sourceRuns ?? 0) + 1; export { m };`;

const head = `
  import { expect, mock, test } from "bun:test";
  import { createRequire } from "node:module";
  const require = createRequire(import.meta.url);
`;

const mocksAndRequires = (from: string) => `
  ${head}
  ${from}
  test("mocks", () => {
    expect(m).toBeInstanceOf(WebAssembly.Module);
    mock.module("./add.wasm", () => ({ default: "mocked" }));
    expect(require("./add.wasm").default ?? require("./add.wasm")).toBe("mocked");
  });
`;

const afterTheMock = `
  ${head}
  test("the mock has ended", () => {
    const value = require("./add.wasm");
    expect(value.default ?? value).toEndWith("add.wasm");
  });
`;

const mocksTwice = (from: string) => `
  ${head}
  ${from}
  test("a source stays a source", () => {
    mock.module("./add.wasm", () => ({ default: "one" }));
    expect(m).toBeInstanceOf(WebAssembly.Module);
    mock.module("./add.wasm", () => ({ default: "two" }));
    expect(m).toBeInstanceOf(WebAssembly.Module);
  });
`;

const own = `import source m from "./add.wasm";`;
const imported = `import { m } from "./source.mjs";`;

describe.concurrent("mock.module() of a file that is loaded as a source", () => {
  test.each([
    ["a mock for require() ends with its test file", mocksAndRequires(own), afterTheMock],
    ["also when another module has loaded the source", mocksAndRequires(imported), afterTheMock],
    ["the source stays when it is mocked twice", mocksTwice(own), undefined],
    ["the source stays when two test files mock it", mocksTwice(own), mocksTwice(imported)],
  ])("%s", async (_, first, second) => {
    using dir = tempDir("lokma-mock-module-source", {
      "add.wasm": add,
      "source.mjs": source,
      "a.test.ts": first,
      ...(second ? { "b.test.ts": second } : {}),
    });
    const files = second ? ["./a.test.ts", "./b.test.ts"] : ["./a.test.ts"];

    await using proc = Bun.spawn({
      cmd: [bunExe(), "test", ...files],
      env: bunEnv,
      cwd: String(dir),
      stdout: "pipe",
      stderr: "pipe",
    });
    const [stderr, exitCode] = await Promise.all([proc.stderr.text(), proc.exited, proc.stdout.text()]);

    expect(stderr).toContain(`${files.length} pass`);
    expect(stderr).toContain("0 fail");
    expect(exitCode).toBe(0);
  });
});
