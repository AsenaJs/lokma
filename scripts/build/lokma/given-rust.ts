/**
 * The Rust crates of another machine, for the link of this one. With LOKMA_RUST_FROM the build compiles no Rust and needs
 * no rustc: the folder has the files that the target `bun-rust` made of the same commit, for the same target and with
 * the same options, and `rlibs.txt` with their names in the order of the link. `release/macos.sh` of AsenaJs/lokma-ci
 * makes it on Linux.
 */
import { existsSync, readFileSync } from "node:fs";
import { basename, resolve } from "node:path";
import { assert } from "../error.ts";
import type { Graph } from "../graph.ts";
import type { RustOutputs } from "../rust.ts";

/** What the link takes, or `undefined` where this machine compiles its Rust itself. */
export function givenRust(n: Graph): RustOutputs | undefined {
  const folder = process.env.LOKMA_RUST_FROM;
  if (!folder) return undefined;
  const list = resolve(folder, "rlibs.txt");
  assert(existsSync(list), `LOKMA_RUST_FROM: ${list} does not exist`);
  const rlibs = readFileSync(list, "utf8")
    .split("\n")
    .filter(Boolean)
    .map(name => resolve(folder, name));
  assert(rlibs.length > 0, `LOKMA_RUST_FROM: ${list} names no crate`);
  for (const path of rlibs) assert(existsSync(path), `LOKMA_RUST_FROM: ${path} does not exist`);
  n.phony("bun-rust", rlibs);
  return {
    rlibs,
    rlibsFor: names => rlibs.filter(path => names.some(name => basename(path).startsWith(`lib${name}-`))),
  };
}
