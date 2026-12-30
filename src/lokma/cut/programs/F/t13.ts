import { connect, createServer } from "node:tls";
const psk = Buffer.alloc(16, 7);
const shared = { ciphers: "PSK", maxVersion: "TLSv1.2" as const };
const server = createServer({ ...shared, pskIdentityHint: "hint", pskCallback: (_: any, identity: string) => (console.log("server", identity), psk) } as any, socket => socket.end("in"));
server.on("tlsClientError", error => console.log("server", (error as any).code));
server.listen(0, "127.0.0.1", () => {
  const client = connect({ ...shared, port: (server.address() as any).port, host: "127.0.0.1", checkServerIdentity: () => undefined, pskCallback: (hint: string) => (console.log("client", hint), { psk, identity: "me" }) } as any);
  client.on("data", data => console.log(String(data)));
  client.on("error", error => (console.log((error as any).code), process.exit(0)));
  client.on("close", () => process.exit(0));
});
