import { Database } from "bun:sqlite";
import { expect, test } from "bun:test";
import { bunEnv, bunExe, tempDir } from "harness";
import { join } from "path";

test("an embedded database of a compiled program is read from its own file", async () => {
  using dir = tempDir("compile-own-name", {
    "program.js": `import db from "./t.db" with { type: "sqlite", embed: "true" };
console.log(JSON.stringify(db.query("select * from t").all()));
`,
  });
  const database = new Database(join(String(dir), "t.db"));
  database.run("create table t(a)");
  database.run("insert into t values (42)");
  database.close();

  const executable = join(String(dir), "program");
  await using build = Bun.spawn({
    cmd: [bunExe(), "build", "--compile", "program.js", "--outfile", executable],
    cwd: String(dir),
    env: bunEnv,
    stdout: "ignore",
    stderr: "pipe",
  });
  expect([await build.stderr.text(), await build.exited]).toEqual([expect.not.stringContaining("error:"), 0]);

  await using run = Bun.spawn({ cmd: [executable], cwd: String(dir), env: bunEnv, stdout: "pipe", stderr: "pipe" });
  const [stdout, stderr, exitCode] = await Promise.all([run.stdout.text(), run.stderr.text(), run.exited]);
  expect({ stdout, stderr, exitCode }).toEqual({ stdout: '[{"a":42}]\n', stderr: "", exitCode: 0 });
});
