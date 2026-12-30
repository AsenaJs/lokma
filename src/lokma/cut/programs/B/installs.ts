const program = process.argv[2]!;
const child = Bun.spawn(program.endsWith(".ts") ? [process.execPath, "--no-install", program] : [program], {
  env: { ...process.env, BUN_OPTIONS: "--install=force" },
  stdout: "inherit",
  stderr: "inherit",
});
console.log("exit", await child.exited, child.signalCode);
