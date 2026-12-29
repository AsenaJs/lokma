const list: any = await import("./a79.ts");
const command = ["sh", "-c", 'echo "{\\"a\\":1}" >&$NODE_CHANNEL_FD; sleep 0.2'];
const child = Bun.spawn({ cmd: command, ...list, serialization: "json" });
console.log("exit", await child.exited);
