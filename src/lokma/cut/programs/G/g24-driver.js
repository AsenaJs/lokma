const at = "new Date(1720000000000)";
const start = zone => ({ TZ: zone, CODE: `return ${at}` });
const later = zone => ({ TZ: "Asia/Tokyo", CODE: `process.env.TZ = ${JSON.stringify(zone)}; return ${at}` });
const all = ["America/New_York", "america/new_york", "EUROPE/BERLIN", "Asia/tokyo", "us/pacific", "posix/europe/oslo", "etc/gmt-3", "utc", "_nowhere"].map(zone => [zone, start(zone)]);
all.push(["America/New_York", later("America/New_York")], ["_nowhere", later("_nowhere")]);
for (const [zone, env] of all) {
  const child = Bun.spawnSync(process.argv.slice(2), { env: { ...process.env, ...env } });
  console.log(zone, child.exitCode, child.stdout.toString(), child.stderr.toString());
}
