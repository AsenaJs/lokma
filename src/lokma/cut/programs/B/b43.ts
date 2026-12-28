const result = Bun.spawnSync({ cmd: ["sleep", "5"], timeout: 60 });
console.log(result.exitedDueToTimeout, result.signalCode);
const child = Bun.spawn({ cmd: ["sleep", "5"], timeout: 60 });
await child.exited;
console.log(child.signalCode);
