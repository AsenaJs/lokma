import { createPrivateKey } from "node:crypto";
import { listen } from "node:quic";
import { certificate, run } from "./lib.ts";

const { cert, key } = certificate();
const endpoint: any = await listen(
  (session: any) => void session.closed.catch(() => {}),
  { sni: { "*": { keys: [createPrivateKey(key)], certs: [Buffer.from(cert)] } }, alpn: ["it"] } as any,
);
await run({
  NODE_NO_WARNINGS: "1",
  PORT: String(endpoint.address.port),
  MORE: JSON.stringify({ alpn: "it", servername: "localhost", ca: cert }),
  LESS: JSON.stringify({ alpn: "it", servername: "localhost", verifyPeer: "manual" }),
});
