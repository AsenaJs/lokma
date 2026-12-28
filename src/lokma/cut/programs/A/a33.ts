import net from "node:net";
const socket = net.connect(Number(process.env.ECHO_PORT), "127.0.0.1", () => socket.write("echo"));
socket.on("data", data => {
  console.log(String(data));
  socket.end();
});
