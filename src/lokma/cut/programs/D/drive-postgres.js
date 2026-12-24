import { run, serve } from "./server.js";
const server = await serve("postgres");
await run({ DATABASE_URL: `postgres://u:p@127.0.0.1:${server.port}/d?sslmode=require` });
await run({ DATABASE_URL: `postgres://u:p@localhost:${server.port}/d?sslmode=verify-full`, NODE_EXTRA_CA_CERTS: server.certPath });
server.close();
