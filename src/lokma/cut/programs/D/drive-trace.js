const program = process.argv[2];
const command = /\.c?js$/.test(program) ? [process.execPath, "run", program] : [program];
const { stdout, stderr, exitCode } = Bun.spawnSync([...command, '["--trace-exit"]']);
console.log(String(stdout).trim(), exitCode, /Exited the environment|--trace-exit/.test(String(stderr)));
