const child = Bun.spawn({
  cmd: JSON.parse(process.env.RUN!),
  ipc(told: any, _: any, given: any) {
    console.log(told, given?.constructor?.name);
    given?.close?.();
  },
});
console.log(await child.exited);
process.exit(0);
