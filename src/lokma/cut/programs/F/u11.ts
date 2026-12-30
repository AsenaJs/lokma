const child = Bun.spawn({ cmd: JSON.parse(process.env.RUN!), stdio: ["ignore", "inherit", "ignore", "ipc"] });
console.log(await child.exited, child.connected);
process.exit(0);
