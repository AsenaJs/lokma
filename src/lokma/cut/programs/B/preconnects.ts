const program = process.argv[2]!;
const child = Bun.spawn(program.endsWith(".ts") ? [process.execPath, "--no-install", program] : [program], {
  env: { ...process.env, BUN_OPTIONS: "--fetch-preconnect=http://127.0.0.1:1" },
  stdout: "inherit",
  stderr: "inherit",
});
console.log("exit", await child.exited, child.signalCode);
