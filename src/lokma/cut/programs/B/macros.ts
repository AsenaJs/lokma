const child = Bun.spawn(process.argv.slice(2), { env: { ...process.env, AT: import.meta.dir }, stdout: "inherit", stderr: "inherit" });
process.exit(await child.exited);
