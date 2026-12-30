const { exitCode } = Bun.spawnSync(["true"]);
console.log("up", exitCode, structuredClone({ a: 1 }).a);
setTimeout(() => {
  console.log("end");
  process.exit(0);
}, 700);
