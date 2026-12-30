const child = Bun.spawn({
  cmd: JSON.parse(process.env.RUN!),
  stdio: ["ignore", "inherit", "inherit", "ipc"],
  ipc(...told: any[]) {
    console.log(told[0], told[2]?.constructor?.name);
    told[2]?.close?.();
  },
});
console.log(await child.exited);
process.exit(0);
