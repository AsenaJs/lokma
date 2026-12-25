import { expect, test } from "bun:test";
import { bunEnv, bunExe } from "harness";
import { generateBuildOptionsRs } from "../../../scripts/build/buildOptionsRs.ts";
import { resolveConfig, type PartialConfig, type Toolchain } from "../../../scripts/build/config.ts";
import type { Graph } from "../../../scripts/build/graph.ts";

const tools = new Proxy({} as Record<string, string | undefined>, {
  get: (_, name) =>
    /version/i.test(String(name)) ? "23.1.1" : /cargo|rust|msvc|ccache|host/i.test(String(name)) ? undefined : "/none",
}) as unknown as Toolchain;

function configOf(partial: PartialConfig) {
  const linux = { os: "linux", arch: "x64", abi: "gnu", buildType: "Release", linuxSysroot: "/none" } as const;
  return resolveConfig({ ...linux, buildDir: "/none/build", ...partial }, tools);
}

function toldToTheRuntime(partial: PartialConfig) {
  let text = "";
  const graph = { file: (path: string, content: string) => ((text = content), path) };
  generateBuildOptionsRs(graph as unknown as Graph, configOf(partial));
  return text.split("\n").filter(line => /pub const (IS_CANARY|CANARY_REVISION):/.test(line));
}

test("a build is a release unless it is asked to be a canary", () => {
  expect(configOf({}).canary).toBe(false);
  expect(configOf({ canary: true }).canary).toBe(true);
  expect(toldToTheRuntime({})).toEqual([
    expect.stringContaining("IS_CANARY: bool = false;"),
    expect.stringContaining('CANARY_REVISION: &str = "0";'),
  ]);
  expect(toldToTheRuntime({ canary: true })[0]).toContain("IS_CANARY: bool = true;");
});

const versions = Bun.spawnSync([bunExe(), "-p", "Bun.version + Bun.version_with_sha"], { env: bunEnv }).stdout.toString();
const isRelease = !/-(canary|debug)/.test(versions);

test.skipIf(!isRelease)("an option of Bun.serve() that is called app is nothing special in a release", async () => {
  const program = `
    const server = Bun.serve({ port: 0, app: "shop", fetch: () => new Response("served") });
    console.log(await (await fetch(server.url)).text());
    await server.stop(true);
    console.log(await import("bun:bake").then(() => "there", () => "not there"));
  `;
  await using proc = Bun.spawn({
    cmd: [bunExe(), "-e", program],
    env: { ...bunEnv, BUN_FEATURE_FLAG_EXPERIMENTAL_BAKE: undefined },
    stdout: "pipe",
    stderr: "pipe",
  });
  const [stdout, stderr, exitCode] = await Promise.all([proc.stdout.text(), proc.stderr.text(), proc.exited]);
  expect(stderr).toBe("");
  expect(stdout).toBe("served\nnot there\n");
  expect(exitCode).toBe(0);
});
