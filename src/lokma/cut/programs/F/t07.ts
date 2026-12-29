import { Duplex } from "node:stream";
import { connect, TLSSocket } from "node:tls";
const { ONE: cert, TWO: key } = process.env as Record<string, string>;
let left: Duplex, right: Duplex;
const end = (other: () => Duplex) => new Duplex({ read() {}, write(chunk, _, done) { setImmediate(() => (other().push(chunk), done())); }, final(done) { other().push(null); done(); } });
left = end(() => right);
right = end(() => left);
const server = new TLSSocket(left, { isServer: true, cert, key } as any);
server.on("data", data => server.write("got " + data));
server.on("error", error => console.log("server", error.message));
const client = connect({ socket: right, servername: "localhost", ca: cert }, () => {
  console.log(client.authorized, client.getPeerCertificate().subject.CN);
  client.write("one");
});
client.on("error", error => console.log("client", error.message));
client.on("data", data => {
  console.log(String(data));
  process.exit(0);
});
