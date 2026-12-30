const child = Bun.spawn(process.argv[2].endsWith(".ts") ? [process.execPath, process.argv[2]] : [process.argv[2]], {
  env: { ...process.env, RUN: JSON.stringify([process.execPath, "--no-install", import.meta.dir + "/sends.js"]) },
  stdout: "inherit",
  stderr: "inherit",
});
const timer = setTimeout(() => child.kill(), 5000);
console.log("exit", await child.exited);
clearTimeout(timer);
