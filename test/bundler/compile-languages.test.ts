import { describe, expect, test } from "bun:test";
import { bunEnv, bunExe, tempDir } from "harness";
import { readFileSync, statSync } from "node:fs";
import { join } from "node:path";
import { canTrim } from "./compile-trim-features";

const german = "1.234,5";
const refused = "was left out of this executable";
const plain = `console.log("hello");`;
const english = `console.log((1234.5).toLocaleString("en-US"), "a".localeCompare("b"));`;
const named = `console.log((1234.5).toLocaleString("de-DE"));`;
const fromOutside = `console.log((1234.5).toLocaleString(process.argv[2]));`;
const loadsPlugin = `await import(process.argv[2]);`;
const sorts = `const letters = () => ["z", "ä", "a"];
console.log(letters().sort((a, b) => a.localeCompare(b)).join(), letters().sort(new Intl.Collator("en-US").compare).join());`;
const inChicago = `console.log(new Date(0).toLocaleString("en", { timeZone: "America/Chicago" }));`;
const makesCode = `console.log(typeof Function("return this;")());`;
const builds = `console.log((await Bun.build({ entrypoints: ["/_nowhere.js"], throw: false })).success);`;
/** The data of all languages take 8.4 MB, the code that reads them 1 MB: a smaller difference means that the data stayed. */
const dataOfLanguages = 5_000_000;

async function run(cmd: string[], cwd: string, env: Record<string, string | undefined> = {}) {
  await using child = Bun.spawn({ cmd, cwd, env: { ...bunEnv, ...env }, stdout: "pipe", stderr: "pipe" });
  const [stdout, stderr, exitCode] = await Promise.all([child.stdout.text(), child.stderr.text(), child.exited]);
  return { stdout, stderr, exitCode };
}

async function buildAndRun(
  source: string,
  flags: string[],
  args: string[] = [],
  env: Record<string, string | undefined> = {},
) {
  using dir = tempDir("compile-languages", {
    "app.ts": source,
    "plugin.js": `try { console.log((1234.5).toLocaleString("de-DE")); } catch (error) { console.log(error.message); }`,
  });
  const cwd = String(dir);
  const build = await run([bunExe(), "build", "--compile", ...flags, "app.ts", "--outfile", "app"], cwd);
  expect(build.stderr).not.toContain("error:");
  expect(build.exitCode).toBe(0);
  const program = await run([`${cwd}/app`, ...args], cwd, env);
  return { ...program, build: build.stdout, size: statSync(`${cwd}/app`).size };
}

/** Such a runtime has the language that the program names, and not the data of all. */
const hasRuntimeOfItsOwn = (program: { build: string }) => program.build.includes("the runtime of this program has");

describe.skipIf(!canTrim)("languages in a compiled program", () => {
  const ways = [[], ["--sealed"], ["--trim"]];

  test.each(ways.map(flags => [flags.join(" ") || "no flag", flags] as const))(
    "%s: only a program that asks for a language carries the data",
    async (_, flags) => {
      const [none, onlyEnglish, one, all] = await Promise.all([
        buildAndRun(plain, flags),
        buildAndRun(english, flags),
        buildAndRun(named, flags),
        buildAndRun(fromOutside, flags, ["de-DE"]),
      ]);
      expect(none.stdout).toBe("hello\n");
      expect(onlyEnglish.stdout).toBe("1,234.5 -1\n");
      expect(one.stdout).toBe(german + "\n");
      expect(all.stdout).toBe(german + "\n");
      expect(all.size - none.size).toBeGreaterThan(dataOfLanguages);
      if (hasRuntimeOfItsOwn(one)) {
        expect(one.size).toBeGreaterThan(onlyEnglish.size);
        expect(all.size - none.size).toBeGreaterThan(2 * (one.size - none.size));
      } else {
        expect(one.size - onlyEnglish.size).toBeGreaterThan(dataOfLanguages);
      }
    },
  );

  test.each(ways.map(flags => [flags.join(" ") || "no flag", flags] as const))(
    "%s: ICU_DATA does not stop a program that names no language",
    async (_, flags) => {
      const result = await buildAndRun(sorts, flags, [], { ICU_DATA: "/nonexistent" });
      expect(result.stdout).toBe("a,ä,z a,ä,z\n");
      expect(result.exitCode).toBe(0);
    },
  );

  test.each(ways.map(flags => [flags.join(" ") || "no flag", flags] as const))(
    "%s: files that would replace the data of ICU are not ignored without a word",
    async (_, flags) => {
      const zones = join(import.meta.dir, "../js/web/intl/intl-golden/zone-files");
      const files = { ICU_TIMEZONE_FILES_DIR: zones };
      const [without, nowhere, kept, whole] = await Promise.all([
        buildAndRun(inChicago, flags, [], files),
        buildAndRun(inChicago, flags, [], { ICU_TIMEZONE_FILES_DIR: "/_nonexistent" }),
        buildAndRun(inChicago, [...flags, "--keep=locale:en"], [], files),
        buildAndRun(inChicago, ["--no-trim"], [], files),
      ]);
      expect(without.stderr).toContain("ICU_TIMEZONE_FILES_DIR is ignored by this executable");
      expect(without.stderr).toContain("--keep=locale:en");
      expect(nowhere.stderr).not.toContain("is ignored");
      expect(kept.stderr).not.toContain("is ignored");
      expect(without.stdout).toBe("12/31/1969, 6:00:00 PM\n");
      expect(kept.stdout).toBe("12/31/1969, 6:09:24 PM\n");
      expect(whole.stdout).toBe(kept.stdout);
      expect([without.exitCode, nowhere.exitCode, kept.exitCode, whole.exitCode]).toEqual([0, 0, 0, 0]);
    },
  );

  test.each(
    [
      ["--trim-locales=tr"],
      ["--trim-locales=tr", "--sealed"],
    ].map(flags => [flags.join(" "), flags] as const),
  )("%s: files that replace time zones do not end a program without English", async (_, flags) => {
    const zones = join(import.meta.dir, "../js/web/intl/intl-golden/zone-files");
    const offset = `console.log("hello", new Date(0).getTimezoneOffset());`;
    for (const TZ of ["America/Chicago", undefined]) {
      const [plainly, there, nowhere] = await Promise.all([
        buildAndRun(offset, flags, [], { TZ }),
        buildAndRun(offset, flags, [], { TZ, ICU_TIMEZONE_FILES_DIR: zones }),
        buildAndRun(offset, flags, [], { TZ, ICU_TIMEZONE_FILES_DIR: "/_nonexistent", ICU_DATA: "/_nonexistent" }),
      ]);
      expect(there.stdout).toBe(plainly.stdout);
      expect(nowhere.stdout).toBe(plainly.stdout);
      expect(there.stderr).toContain("ICU_TIMEZONE_FILES_DIR is ignored by this executable");
      expect(nowhere.stderr).not.toContain("is ignored");
      expect([plainly.exitCode, there.exitCode, nowhere.exitCode]).toEqual([0, 0, 0]);
    }
  });

  test.each([
    ["the folder around the package", "", true],
    ["the folder of the package", "/icudt79l", true],
    ["the folder of the package with a slash behind it", "/icudt79l/", false],
  ])("ICU_DATA: %s", async (_, behind, isRead) => {
    using data = tempDir("icu-data", {
      "icudt79l/zoneinfo64.res": readFileSync(
        join(import.meta.dir, "../js/web/intl/intl-golden/zone-files/zoneinfo64.res"),
      ),
    });
    const files = { ICU_DATA: String(data) + behind };
    const [without, whole] = await Promise.all([
      buildAndRun(inChicago, [], [], files),
      buildAndRun(inChicago, ["--no-trim"], [], files),
    ]);
    expect(without.stdout).toBe("12/31/1969, 6:00:00 PM\n");
    expect(whole.stdout).toBe(isRead ? "12/31/1969, 6:09:24 PM\n" : "12/31/1969, 6:00:00 PM\n");
    expect(without.stderr.includes("ICU_DATA is ignored by this executable")).toBe(isRead);
    expect([without.exitCode, whole.exitCode]).toEqual([0, 0]);
  });

  test("a language from outside keeps all", async () => {
    const result = await buildAndRun(fromOutside, [], ["de-DE"]);
    expect(result.stdout).toBe(german + "\n");
  });

  test("TZ written with a colon does not end a program without English", async () => {
    const offset = `console.log(new Date(0).getTimezoneOffset());`;
    const result = await buildAndRun(offset, ["--trim-locales=tr"], [], { TZ: "US:Pacific" });
    expect(result.stdout).toBe("480\n");
    expect(result.exitCode).toBe(0);
  });

  test("--no-trim keeps all", async () => {
    const [none, whole] = await Promise.all([buildAndRun(plain, []), buildAndRun(plain, ["--no-trim"])]);
    expect(whole.size - none.size).toBeGreaterThan(8_000_000);
  });

  test("a file that the build has not seen gets an error, or the language with --keep", async () => {
    const [without, kept] = await Promise.all([
      buildAndRun(loadsPlugin, [], ["./plugin.js"]),
      buildAndRun(loadsPlugin, ["--keep=locale:de"], ["./plugin.js"]),
    ]);
    expect(without.build).toContain("trim: left out the languages other than English");
    expect(without.stdout).toContain(refused);
    expect(without.stdout).toContain("--keep=locale:de");
    expect(without.exitCode).toBe(0);
    expect(kept.stdout).toBe(german + "\n");
    expect(kept.size - without.size).toBeGreaterThan(dataOfLanguages);
  });

  test.each([
    ["Function, no flag", makesCode, [], "object\n"],
    ["Bun.build, --trim", builds, ["--trim"], "false\n"],
  ] as const)("%s: the data of the languages leave a program that the build cannot prove", async (_, source, flags, says) => {
    const [without, kept] = await Promise.all([
      buildAndRun(source, [...flags]),
      buildAndRun(source, [...flags, "--keep=locale:de"]),
    ]);
    expect(without.stdout).toBe(says);
    expect(kept.stdout).toBe(says);
    expect(kept.size - without.size).toBeGreaterThan(dataOfLanguages);
  });
});
