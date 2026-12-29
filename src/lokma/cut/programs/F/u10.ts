const child = Bun.spawn({ cmd: JSON.parse(process.env.RUN!), ipc: undefined, stderr: "ignore" });
console.log(await child.exited, child.connected);
process.exit(0);
