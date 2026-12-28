import { command } from "./lib.ts";

const child = Bun.spawn(command(process.argv[2]!), {
  stdio: ["ignore", "inherit", "inherit"],
  ipc: message => console.log("parent got", message),
});
setTimeout(() => child.connected && child.send({ hello: "child" }), 200);
setTimeout(() => child.connected && child.disconnect(), 700);
const code = await child.exited;
process.exit(code);
