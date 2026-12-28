import { certificate, run } from "./lib.ts";

const server = Bun.serve({ hostname: "127.0.0.1", port: 0, tls: certificate(), fetch: () => new Response("it") });
await run({ MORE: JSON.stringify({ hostname: "127.0.0.1", port: server.port, tls: { rejectUnauthorized: false } }) });
