const command = process.argv.slice(2);
const child = Bun.spawn(command, {
  env: { ...process.env, IS: "ipc", RUN: JSON.stringify([process.execPath, "-e", "process.send('told', () => process.exit(0))"]) },
  stdout: "inherit",
  stderr: "ignore",
});
console.log("exit", await child.exited);
