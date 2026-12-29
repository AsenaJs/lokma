const child = Bun.spawn({ cmd: JSON.parse(process.env.RUN!), ipc: (told: any) => console.log(told) });
console.log(await child.exited);
process.exit(0);
