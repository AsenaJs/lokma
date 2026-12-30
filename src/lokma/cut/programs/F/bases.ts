import { connect, createServer, type Socket } from "node:net";
import { createServer as createSafe } from "node:tls";
import { certificate, run } from "./lib.ts";

const listen = (server: any) => new Promise<number>(done => server.listen(0, "127.0.0.1", () => done(server.address().port)));
const { cert, key } = certificate();
const quiet = (socket: Socket) => void socket.on("error", () => {});
const rubbish = await listen(createServer(socket => (quiet(socket), socket.once("data", () => socket.end("rubbish\r\n")), setTimeout(() => socket.writable && socket.end("rubbish\r\n"), 100))));
const safe = await listen(createSafe({ cert, key }, socket => (quiet(socket), socket.once("data", () => socket.end("rubbish\r\n")))));
const asked = await listen(
  createServer(socket => {
    quiet(socket);
    socket.once("data", () => {
      socket.pause();
      const inner = connect(safe, "127.0.0.1", () => (socket.write("S"), socket.pipe(inner), inner.pipe(socket)));
      quiet(inner);
    });
  }),
);
await run({
  CERT: cert,
  NOWHERE: "redis://127.0.0.1:1", RUBBISH: `redis://127.0.0.1:${rubbish}`, SAFE: `rediss://localhost:${safe}`,
  PG_NOWHERE: "postgres://u:p@127.0.0.1:1/d", PG_RUBBISH: `postgres://u:p@127.0.0.1:${rubbish}/d`, PG_SAFE: `postgres://u:p@localhost:${asked}/d?sslmode=require`,
  MY_NOWHERE: "mysql://u:p@127.0.0.1:1/d", MY_RUBBISH: `mysql://u:p@127.0.0.1:${rubbish}/d`,
});
