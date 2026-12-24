import { generateKeyPairSync, sign } from "node:crypto";

/** How the program is started: the built one by itself, its source with the stock `bun` that runs the driver. */
export const command = (path: string) => (/\.[cm]?[jt]s$/.test(path) ? [process.execPath, "run", path] : [path]);

const der = (tag: number, ...parts: Uint8Array[]) => {
  const body = Buffer.concat(parts);
  const size = body.length < 128 ? [body.length] : body.length < 256 ? [0x81, body.length] : [0x82, body.length >> 8, body.length & 255];
  return Buffer.concat([Buffer.from([tag, ...size]), body]);
};
const hex = (text: string) => Buffer.from(text, "hex");

/** A certificate for `localhost` that was made just now, so that no key lies in a file. */
export function certificate() {
  const { privateKey, publicKey } = generateKeyPairSync("ec", { namedCurve: "P-256" });
  const algorithm = der(0x30, hex("06082a8648ce3d040302"));
  const name = der(0x30, der(0x31, der(0x30, hex("0603550403"), der(0x0c, Buffer.from("localhost")))));
  const names = der(0x30, hex("0603551d11"), der(0x04, der(0x30, der(0x82, Buffer.from("localhost")), der(0x87, Buffer.from([127, 0, 0, 1])))));
  const body = der(
    0x30,
    der(0xa0, hex("020102")),
    hex("020101"),
    algorithm,
    name,
    der(0x30, der(0x17, Buffer.from("200101000000Z")), der(0x17, Buffer.from("491231235959Z"))),
    name,
    publicKey.export({ type: "spki", format: "der" }),
    der(0xa3, der(0x30, names)),
  );
  const signature = der(0x03, Buffer.from([0]), sign("sha256", body, privateKey));
  const text = der(0x30, body, algorithm, signature).toString("base64").replace(/.{1,64}/g, "$&\n");
  const kind = "CERTIFICATE-----\n";
  return {
    cert: `-----BEGIN ${kind}${text}-----END ${kind}`,
    key: privateKey.export({ type: "pkcs8", format: "pem" }).toString(),
  };
}

export function freePort() {
  const listener = Bun.listen({ hostname: "127.0.0.1", port: 0, socket: { data() {} } });
  const { port } = listener;
  listener.stop(true);
  return port;
}

/** Starts the program as a server on `PORT`, calls `ask` once it listens, and stops it. Its own output comes last. */
export async function withServer(env: Record<string, string>, ask: (port: number) => Promise<void>) {
  const port = freePort();
  const server = Bun.spawn(command(process.argv[2]!), {
    env: { ...process.env, ...env, PORT: String(port) },
    stdout: "pipe",
    stderr: "pipe",
  });
  const isUp = async () => {
    try {
      const socket = await Bun.connect({ hostname: "127.0.0.1", port, socket: { data() {} } });
      socket.end();
      return true;
    } catch {
      return false;
    }
  };
  for (let i = 0; i < 200 && server.exitCode === null && !(await isUp()); i++) await Bun.sleep(20);
  if (server.exitCode === null) {
    try {
      await ask(port);
    } catch (error: any) {
      console.log("driver:", error.code ?? error.name);
    }
    await Bun.sleep(30);
  }
  const ended = server.exitCode;
  server.kill("SIGKILL");
  await server.exited;
  const text = (await server.stdout.text()) + (await server.stderr.text());
  console.log(text.replaceAll(String(port), "PORT").trim());
  if (ended !== null) console.log("ended", ended);
  process.exit(ended ?? 0);
}

/** Runs the program to its end and takes over its exit code. */
export async function run(env: Record<string, string>, options: { stdin?: string } = {}) {
  const program = Bun.spawn(command(process.argv[2]!), {
    env: { ...process.env, ...env },
    stdin: options.stdin === undefined ? "ignore" : Buffer.from(options.stdin),
    stdout: "inherit",
    stderr: "inherit",
  });
  process.exit(await program.exited);
}
