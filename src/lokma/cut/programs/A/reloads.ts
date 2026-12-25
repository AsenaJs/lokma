const child = Bun.spawn(process.argv.slice(2), { env: { ...process.env, GIVEN: '{"tls":{}}' }, stdout: "inherit", stderr: "ignore" });
console.log("exit", await child.exited);
