import { run, serve } from "./server.js";
const server = await serve("redis");
await run({ REDIS_URL: `rediss://127.0.0.1:${server.port}`, NODE_TLS_REJECT_UNAUTHORIZED: "0" });
await run({ REDIS_URL: `rediss://localhost:${server.port}`, NODE_EXTRA_CA_CERTS: server.certPath });
server.close();
