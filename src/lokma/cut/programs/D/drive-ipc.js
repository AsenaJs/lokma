const program = process.argv[2];
const child = Bun.spawn({
  cmd: program.endsWith(".js") ? [process.execPath, program] : [program],
  serialization: "advanced",
  stdio: ["ignore", "inherit", "inherit"],
  ipc: message => console.log("parent got", message),
});
child.send({ pattern: /a(b)/gi, map: new Map([[1, 2]]), date: new Date(0) });
process.exitCode = await child.exited;
