const at = "new Date(1720000000000)";
for (const env of [{ TZ: "US:Pacific", CODE: `return ${at}` }, { TZ: "Asia/Tokyo", CODE: `process.env.TZ = "US:Pacific"; return ${at}` }]) {
  const child = Bun.spawnSync(process.argv.slice(2), { env: { ...process.env, ...env } });
  console.log(child.exitCode, child.stdout.toString(), child.stderr.toString());
}
