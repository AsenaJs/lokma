import { createServer, get } from "node:https";
const { ONE: cert, TWO: key } = process.env as Record<string, string>;
const server = createServer({ cert, key }, (request, response) => {
  const socket: any = request.socket;
  response.end(`${socket.encrypted} ${socket.getProtocol()} ${socket.getCipher().name} ${socket.servername}`);
});
server.listen(0, "127.0.0.1", () => {
  get({ port: (server.address() as any).port, host: "127.0.0.1", servername: "localhost", ca: cert, agent: false }, response => {
    response.on("data", data => console.log(String(data))).on("end", () => process.exit(0));
  });
});
