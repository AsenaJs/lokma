import { certificate, run } from "./lib.ts";

const { cert, key } = certificate();
await run({ NODE_NO_WARNINGS: "1", DATA: JSON.stringify({ pair: [cert, key], more: { alpn: "it", servername: "localhost", verifyPeer: "manual" } }) });
