/**
 * Makes what `../napi.c` includes: the addons as libraries, and `checks.js` as a C string.
 *
 *     bun prepare.ts <output directory>
 */
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import path from "node:path";

const output = path.resolve(process.argv[2]!);
const headers = path.resolve(import.meta.dir, "../../../runtime/napi");
mkdirSync(output, { recursive: true });

/** The names of Node-API that an addon does not find in itself come from the program that loads it. The linker of macOS has to be told. */
const undefinedNames = process.platform === "darwin" ? ["-undefined", "dynamic_lookup"] : [];

function library(source: string, name: string): string {
  const file = path.join(output, name);
  const command = ["clang", "-std=gnu17", "-shared", "-fPIC", "-g1", "-Wall", "-Wno-unused-function", `-I${headers}`, ...undefinedNames];
  const result = Bun.spawnSync([...command, path.join(import.meta.dir, source), "-o", file], {
    stdout: "inherit",
    stderr: "inherit",
  });
  if (!result.success) process.exit(1);
  return file;
}

const texts = {
  NAPI_TEST_ADDON: library("addon.c", "addon.node"),
  NAPI_TEST_REGISTERED: library("registered.c", "registered.node"),
  NAPI_TEST_NO_ENTRY: library("no-entry.c", "no-entry.node"),
  NAPI_TEST_EXPERIMENTAL: library("experimental.c", "experimental.node"),
  NAPI_TEST_CHECKS: readFileSync(path.join(import.meta.dir, "checks.js"), "utf8"),
};

writeFileSync(
  path.join(output, "addons.h"),
  Object.entries(texts)
    .map(([name, value]) => `#define ${name} ${JSON.stringify(value)}\n`)
    .join(""),
);
