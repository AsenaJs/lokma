const program = process.argv[2]!;
const isStock = program.endsWith(".ts");
const child = Bun.spawn(isStock ? [process.execPath, "--no-install", program] : [program], {
  env: { ...process.env, ...(isStock ? {} : { BUN_OPTIONS: "--aot-checked=0" }) },
  stdin: Bun.file("/dev/null"),
  stdout: "inherit",
  stderr: "inherit",
});
console.log("exit", await child.exited, child.signalCode);
