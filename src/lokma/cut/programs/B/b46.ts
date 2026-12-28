const count = Number(process.env.LOKMA_COUNT ?? 0);
if (count < 3) {
  const env = { ...process.env, BUN_BE_BUN: "1", LOKMA_COUNT: String(count + 1) };
  const child = Bun.spawnSync([process.execPath, "-e", "console.log(5)"], { env });
  console.log(child.exitCode, child.stdout.toString() + child.stderr.toString());
}
