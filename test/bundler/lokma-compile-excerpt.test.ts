import { describe, expect, test } from "bun:test";
import { bunEnv, bunExe, tempDir } from "harness";
import { join } from "path";

const program = `function thrower() {
  const marker = 1;
  throw new Error("boom " + marker);
}
try {
  thrower();
} catch (error) {
  console.log(Bun.inspect(error));
}
thrower();
`;

async function built(flags: string[]) {
  using dir = tempDir("compile-excerpt", { "program.js": program });
  const executable = join(String(dir), "program");
  const build = Bun.spawn({
    cmd: [bunExe(), "build", "--compile", ...flags, "program.js", "--outfile", executable],
    cwd: String(dir),
    env: bunEnv,
    stdout: "ignore",
    stderr: "pipe",
  });
  expect([await build.stderr.text(), await build.exited]).toEqual([expect.not.stringContaining("error:"), 0]);
  await using run = Bun.spawn({ cmd: [executable], cwd: String(dir), env: bunEnv, stdout: "pipe", stderr: "pipe" });
  const [stdout, stderr, exitCode] = await Promise.all([run.stdout.text(), run.stderr.text(), run.exited]);
  return { stdout, stderr, exitCode };
}

describe.concurrent("a compiled program shows the lines above an error", () => {
  test.each([[[]], [["--no-trim"]], [["--bytecode"]], [["--format=cjs"]]])("%j", async flags => {
    const { stdout, stderr, exitCode } = await built(flags);
    const excerpt = /\d+ \| {3}const marker = 1;\n\d+ \| {3}throw new Error\("boom " \+ marker\);\n/;
    expect(stdout).toMatch(excerpt);
    expect(stderr).toMatch(excerpt);
    expect(exitCode).toBe(1);
  });
});
