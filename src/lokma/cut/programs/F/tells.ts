const child = Bun.spawn(process.argv[2]!.endsWith(".ts") ? [process.execPath, "run", process.argv[2]!] : [process.argv[2]!], {
  stdout: "inherit",
  stderr: "inherit",
  ipc() {},
});
child.send({ told: "hello" });
const timer = setTimeout(() => child.kill(), 4000);
console.log("exit", await child.exited);
clearTimeout(timer);
process.exit(0);
