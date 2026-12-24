import { createPrivateKey } from "node:crypto";
import { connect, listen } from "node:quic";
const { pair, more } = JSON.parse(process.env.DATA!);
const endpoint: any = await listen(
  async (session: any) => {
    const info = await session.opened;
    console.log("server", info.protocol);
  },
  { sni: { "*": { keys: [createPrivateKey(pair[1])], certs: [Buffer.from(pair[0])] } }, alpn: ["it"] } as any,
);
const session: any = await connect(endpoint.address, more);
const info = await session.opened;
console.log("client", info.protocol, session.certificate, session.peerCertificate?.subject);
process.exit(0);
