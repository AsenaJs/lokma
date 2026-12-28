const child = Bun.spawn({
  cmd: process.argv.slice(2),
  stdin: "ignore",
  stdout: "pipe",
  stderr: "pipe",
  ipc: message => console.log("parent got", message),
});
child.send({ hello: 1 });
const timer = setTimeout(() => child.disconnect(), 700);
const shown = await Promise.all([new Response(child.stdout).text(), new Response(child.stderr).text()]);
await child.exited;
clearTimeout(timer);
console.log(shown.join(""));
console.log("exit", child.exitCode, child.signalCode);
