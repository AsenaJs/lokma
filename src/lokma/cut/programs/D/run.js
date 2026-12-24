export function run(options = {}) {
  const program = process.argv[2];
  const { stderr = "inherit", env = {}, args = [], input = "" } = options;
  const command = /\.c?js$/.test(program) ? [process.execPath, "run", program, ...args] : [program, ...args];
  const child = Bun.spawnSync(command, { env: { ...process.env, ...env }, stdin: Buffer.from(input), stdout: "inherit", stderr });
  if (child.signalCode) console.log(child.signalCode);
  process.exitCode = child.exitCode ?? 1;
}
