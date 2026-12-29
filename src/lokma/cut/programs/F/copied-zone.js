const script = 'cp /usr/share/zoneinfo/Asia/Kolkata "$0/zone" && exec bwrap --dev-bind / / --tmpfs /etc --ro-bind "$0/zone" /etc/localtime "$@"';
const { mkdtempSync, rmSync } = await import("node:fs");
const folder = mkdtempSync("/tmp/lokma-cut-");
const { TZ, ...env } = process.env;
const child = Bun.spawn(["sh", "-c", script, folder, ...process.argv.slice(2)], {
  env: { ...env, GIVEN: '{"expires":"Tue, 01 Jan 2030 00:00:00 GMT"}' },
  stdout: "inherit",
  stderr: "inherit",
});
const code = await child.exited;
rmSync(folder, { recursive: true });
process.exit(code);
