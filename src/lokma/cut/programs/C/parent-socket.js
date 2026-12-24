import { spawn } from "node:child_process";
import net from "node:net";
const [command, ...rest] = process.argv.slice(2);
const child = spawn(command, rest, { stdio: ["ignore", "pipe", "pipe", "ipc"] });
let shown = "";
for (const stream of [child.stdout, child.stderr]) stream.on("data", data => (shown += data));
const timer = setTimeout(() => child.kill(), 4000);
const server = net.createServer(socket => child.send({ take: "socket" }, socket));
server.listen(0, "127.0.0.1", () => {
  const client = net.connect(server.address().port, "127.0.0.1");
  client.on("data", data => console.log("client got", String(data)));
  client.on("error", error => console.log(error.code));
  client.on("close", () => server.close());
});
child.on("close", (code, signal) => {
  clearTimeout(timer);
  process.stdout.write(shown);
  console.log("exit", code, signal);
  process.exit();
});
