const child = Bun.spawn(process.argv.slice(2), { env: { ...process.env, GIVEN: '[{"tls":{}},{"tls":[]},{"tls":{"key":null,"cert":null}},{}]' }, stdout: "inherit", stderr: "ignore" });
console.log("exit", await child.exited);
