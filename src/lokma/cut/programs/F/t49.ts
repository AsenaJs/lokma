import { connect, createServer } from "node:tls";
const { ONE: cert, TWO: key } = process.env as Record<string, string>;
let served = 0;
const server = createServer({ cert, key }, socket => (served++, socket.on("error", () => {}), socket.end("x")));
server.listen(0, "127.0.0.1", async () => {
  const { port } = server.address() as any;
  const ask = () => new Promise<boolean>(done => {
    const client = connect({ port, host: "127.0.0.1", servername: "localhost", ca: cert });
    client.on("data", () => {}).on("close", failed => done(!failed)).on("error", () => {});
  });
  console.log((await Promise.all(Array.from({ length: 80 }, ask))).filter(Boolean).length, served);
  process.exit(0);
});
