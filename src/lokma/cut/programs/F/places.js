const inside = ["bwrap", "--dev-bind", "/", "/", "--tmpfs", "/usr/share/zoneinfo"];
const child = Bun.spawn([...inside, ...process.argv.slice(2)], {
  env: { ...process.env, PLACE: "America/Sao_Paulo" },
  stdout: "inherit",
  stderr: "inherit",
});
process.exit(await child.exited);
