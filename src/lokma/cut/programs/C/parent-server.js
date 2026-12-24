import { spawn } from "node:child_process";
import net from "node:net";
const [command, ...rest] = process.argv.slice(2);
const child = spawn(command, rest, { stdio: ["ignore", "pipe", "pipe", "ipc"] });
let shown = "";
for (const stream of [child.stdout, child.stderr]) stream.on("data", data => (shown += data));
const server = net.createServer(socket => socket.end("from the parent"));
const timer = setTimeout(() => child.kill(), 4000);
server.listen(0, "127.0.0.1", () => {
  const { port } = server.address();
  child.send({ take: "server" }, server);
  child.on("message", message => {
    server.close();
    if (!message.serves) return child.kill();
    const client = net.connect(port, "127.0.0.1");
    client.on("data", data => console.log("client got", String(data)));
    client.on("close", () => child.kill());
  });
});
child.on("close", (code, signal) => {
  clearTimeout(timer);
  process.stdout.write(shown);
  console.log("exit", code, signal);
  process.exit();
});
