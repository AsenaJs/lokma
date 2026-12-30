import { connect, createSecureContext, createServer } from "node:tls";
const { ONE: cert, TWO: key } = process.env as Record<string, string>;
const server = createServer({ cert, key, SNICallback: (name, done) => void setTimeout(() => (name === "bad.it" ? done(new Error("no")) : done(null, createSecureContext({ cert, key }))), 5) }, socket => (console.log("server", (socket as any).servername), socket.end("x")));
server.addContext("two.it", { cert, key });
server.on("tlsClientError", () => console.log("refused"));
server.listen(0, "127.0.0.1", async () => {
  for (const servername of ["one.it", "bad.it"]) {
    await new Promise<void>(done => {
      const client = connect({ port: (server.address() as any).port, host: "127.0.0.1", servername, rejectUnauthorized: false }, () => console.log("open", servername));
      client.on("error", () => {}).on("data", () => {}).on("close", () => done());
    });
  }
  process.exit(0);
});
