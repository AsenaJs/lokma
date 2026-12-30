import { run } from "./lib.ts";

const at = (body: string, status = 200) => Bun.serve({ hostname: "127.0.0.1", port: 0, fetch: () => new Response(body || null, { status }) }).port;
await run({ NOWHERE: "http://127.0.0.1:1", RUBBISH: `http://127.0.0.1:${at("<rubbish", 500)}`, EMPTY: `http://127.0.0.1:${at("")}` });
