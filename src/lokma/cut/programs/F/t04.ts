import { readFileSync } from "node:fs";
import { createServer } from "node:https";
import { createHash } from "node:crypto";
const server = createServer({ cert: process.env.ONE, key: process.env.TWO }, (request, response) => {
  const path = request.url!;
  if (path === "/") return void response.end("root");
  if (path === "/fixed") return response.setHeader("x-one", "1"), void response.end("x".repeat(70000));
  if (path === "/file") return void response.end(readFileSync("/etc/services"));
  if (path === "/empty") return response.writeHead(204), void response.end();
  if (path === "/away") return response.writeHead(302, { location: "/fixed" }), void response.end();
  if (path === "/echo") return void request.pipe(response);
  if (path === "/stream") return response.flushHeaders(), response.write("one"), void setTimeout(() => (response.write("y".repeat(200000)), response.addTrailers({ a: "b" }), response.end()), 5);
  if (path === "/slow") {
    const timer = setInterval(() => response.write("tick"), 20);
    return void response.on("close", () => clearInterval(timer));
  }
  response.writeHead(404).end("none");
});
server.on("upgrade", (request, socket) => {
  const accept = createHash("sha1").update(request.headers["sec-websocket-key"] + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest("base64");
  socket.write("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " + accept + "\r\n\r\n");
  socket.once("data", () => socket.write(Buffer.from([0x81, 2, 0x6f, 0x6b])));
  socket.on("error", () => {});
});
server.listen(Number(process.env.PORT));
