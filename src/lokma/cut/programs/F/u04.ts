console.log(String(Bun.spawnSync(["echo", "from a child"]).stdout).trim());
setTimeout(() => {}, 300);
