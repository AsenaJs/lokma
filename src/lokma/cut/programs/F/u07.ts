const child = Bun.spawn({ cmd: ["sleep", "1"], ipc() {} });
for (const given of [{}, 1, "a", []])
  try {
    child.send("told", given as any);
    console.log("sent");
  } catch (error: any) {
    console.log(error.name, error.code, error.message);
  }
child.kill();
process.exit(0);
