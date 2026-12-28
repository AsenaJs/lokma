import net from "node:net";
import tls from "node:tls";
import { mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

export async function serve(kind) {
  const folder = mkdtempSync(join(tmpdir(), "cut-set-"));
  const [keyPath, certPath] = [join(folder, "key.pem"), join(folder, "cert.pem")];
  const made = Bun.spawnSync(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", keyPath, "-out", certPath, "-days", "2", "-subj", "/CN=other.test", "-addext", "subjectAltName=DNS:other.test"]);
  if (!made.success) throw new Error("openssl made no certificate");
  const [key, cert] = [readFileSync(keyPath), readFileSync(certPath)];
  const number = value => { const bytes = Buffer.alloc(4); bytes.writeInt32BE(value); return bytes; };
  const message = (tag, body) => Buffer.concat([Buffer.from(tag), number(body.length + 4), body]);
  const greet = data => data.readInt32BE(4) === 196608 ? Buffer.concat([message("R", number(0)), message("Z", Buffer.from("I"))]) : "";
  const reply = data => String(data).includes("HELLO") ? "%1\r\n+server\r\n+redis\r\n" : "+PONG\r\n";
  const answer = kind === "postgres" ? greet : reply;
  const talk = socket => socket.on("error", () => {}).on("data", data => socket.write(answer(data)));
  const server = kind === "postgres"
    ? net.createServer(socket => socket.on("error", () => {}).once("data", () => { socket.write("S"); talk(new tls.TLSSocket(socket, { isServer: true, key, cert })); }))
    : tls.createServer({ key, cert }, talk).on("tlsClientError", () => {});
  await new Promise(done => server.listen(0, "127.0.0.1", done));
  return { port: server.address().port, certPath, close() { rmSync(folder, { recursive: true }); process.exit(); } };
}

export async function run(env) {
  const program = process.argv[2];
  const child = Bun.spawn(program.endsWith(".js") ? [process.execPath, "run", program] : [program], { env: { ...process.env, ...env }, stdout: "inherit", stderr: "inherit" });
  console.log("exit", await child.exited);
}
