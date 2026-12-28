import { expect, test } from "bun:test";
import { bunEnv, bunExe, isWindows, tempDir } from "harness";
import { join } from "node:path";

const program = `
  const date = new Date("2026-06-01T12:00:00Z");
  console.log(date.getHours(), date.getTimezoneOffset(), date.toLocaleTimeString("en-US"));
`;

async function outputOf(command: string[], cwd: string, timeZone?: string) {
  const { TZ, ...env } = bunEnv;
  await using process = Bun.spawn(command, {
    cwd,
    env: timeZone === undefined ? env : { ...env, TZ: timeZone },
    stdout: "pipe",
    stderr: "pipe",
  });
  const [out, err, code] = await Promise.all([process.stdout.text(), process.stderr.text(), process.exited]);
  return { out: out.trim(), err, code };
}

test.skipIf(isWindows)("a compiled program takes the zone of TZ at its start", async () => {
  using folder = tempDir("compile-time-zone", { "program.ts": program, "run/.env": "TZ=Asia/Tokyo" });
  const root = String(folder);
  const file = join(root, "program");
  const build = await outputOf([bunExe(), "build", "--compile", "program.ts", "--outfile", file], root);
  expect(build.err).not.toContain("error:");
  expect(build.code).toBe(0);

  const run = async (timeZone?: string) => (await outputOf([file], join(root, "run"), timeZone)).out;
  expect(await run("Europe/Berlin")).toBe("14 -120 2:00:00 PM");
  expect(await run("europe/berlin")).toBe("14 -120 2:00:00 PM");
  expect(await run("GMT+3")).toBe("12 0 12:00:00 PM");
  expect(await run("Nowhere/City")).toBe("12 0 12:00:00 PM");
  expect(await run()).toBe(await outputOf([file], root).then(({ out }) => out));
});
