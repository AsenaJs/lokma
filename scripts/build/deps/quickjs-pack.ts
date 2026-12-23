import { resolve } from "node:path";
import type { Config } from "../config.ts";
import { depBuildDir, type GenStep } from "../source.ts";
import { toolIdentityFile } from "../tools.ts";

/** Where `lokma` can start a packed program: the starter of src/lokma/pack makes Linux system calls of x86-64. */
export function packs(cfg: Config): boolean {
  return cfg.linux && cfg.x64;
}

export function packStarter(cfg: Config): string {
  return resolve(depBuildDir(cfg, "quickjs"), "pack-starter");
}

/**
 * The program that stands in front of a packed one: static, without libc, linked far above the programs that it unpacks
 * to their own addresses.
 */
export function packSteps(cfg: Config): GenStep[] {
  if (!packs(cfg)) return [];
  const directory = resolve(cfg.cwd, "src", "lokma", "pack", "starter");
  const sources = ["starter.c", "unzstd.c"].map(name => resolve(directory, name));
  return [
    {
      outputs: [packStarter(cfg)],
      inputs: [...sources, toolIdentityFile(cfg, "cc")],
      cmd: [
        cfg.cc,
        "--target=x86_64-unknown-linux-gnu",
        "-O2",
        "-static",
        "-nostdlib",
        "-ffreestanding",
        "-fno-stack-protector",
        "-fno-builtin",
        "-fno-pic",
        "-fno-asynchronous-unwind-tables",
        "-mcmodel=large",
        "-fuse-ld=lld",
        "-Wl,--image-base=0x7000000000",
        "-Wl,-z,noseparate-code",
        "-Wl,-z,noexecstack",
        "-Wl,--gc-sections",
        "-Wl,--build-id=none",
        "-s",
        sources[0]!,
        "-o",
        packStarter(cfg),
      ],
      cwd: cfg.cwd,
      desc: "starter of packed programs",
    },
  ];
}
