const { stdout, stderr, exitCode } = Bun.spawnSync(process.argv.slice(2), { env: process.env });
console.log(String(stdout) + "standard error:\n" + String(stderr) + "exit", exitCode);
