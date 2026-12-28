import { expect, test } from "bun:test";
import { bunEnv, bunRun, tempDir } from "harness";
import { readdirSync, readFileSync, statSync, writeFileSync } from "node:fs";
import { join } from "node:path";

const source = `/*${Buffer.alloc(64 * 1024, "*")}*/\nconsole.log("hello");\n`;

function cacheOf(dir: string) {
  const cache = join(dir, "cache");
  return { cache, env: { ...bunEnv, BUN_RUNTIME_TRANSPILER_CACHE_PATH: cache, BUN_DEBUG_ENABLE_RESTORE_FROM_TRANSPILER_CACHE: "1" } };
}

function onlyEntry(cache: string) {
  const entries = readdirSync(cache);
  expect(entries).toEqual([expect.stringMatching(/^[0-9a-f]{16}\.lokma(\.debug)?\.pile$/)]);
  return entries[0];
}

const namesOfBun = (entry: string) => [".pile", ".debug.pile"].map(end => entry.slice(0, 16) + end);

test("a file of the stock bun for the same source is left alone, and ours stays", async () => {
  using dir = tempDir("cache-name", { "a.js": source });
  const { cache, env } = cacheOf(String(dir));
  expect(await bunRun(join(String(dir), "a.js"), env)).toSpawn("hello");
  const entry = onlyEntry(cache);
  const ours = readFileSync(join(cache, entry));
  const { ino, mtimeMs } = statSync(join(cache, entry));

  for (const name of namesOfBun(entry)) writeFileSync(join(cache, name), "theirs");
  expect(await bunRun(join(String(dir), "a.js"), env)).toSpawn("hello");

  expect(readdirSync(cache).sort()).toEqual([entry, ...namesOfBun(entry)].sort());
  for (const name of namesOfBun(entry)) expect(readFileSync(join(cache, name), "utf8")).toBe("theirs");
  expect(readFileSync(join(cache, entry)).equals(ours)).toBeTrue();
  expect(statSync(join(cache, entry))).toMatchObject({ ino, mtimeMs });
});

test("ours is written beside a file of the stock bun that was there first", async () => {
  using first = tempDir("cache-name", { "a.js": source });
  const known = cacheOf(String(first));
  expect(await bunRun(join(String(first), "a.js"), known.env)).toSpawn("hello");
  const entry = onlyEntry(known.cache);

  using dir = tempDir("cache-name", { "a.js": source, cache: {} });
  const { cache, env } = cacheOf(String(dir));
  for (const name of namesOfBun(entry)) writeFileSync(join(cache, name), "theirs");
  expect(await bunRun(join(String(dir), "a.js"), env)).toSpawn("hello");

  expect(readdirSync(cache).sort()).toEqual([entry, ...namesOfBun(entry)].sort());
  for (const name of namesOfBun(entry)) expect(readFileSync(join(cache, name), "utf8")).toBe("theirs");
});
