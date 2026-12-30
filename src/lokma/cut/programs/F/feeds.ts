import { gzipSync } from "node:zlib";
import { run } from "./lib.ts";

const server = Bun.serve({
  hostname: "127.0.0.1", port: 0,
  async fetch(request) {
    const path = new URL(request.url).pathname;
    if (path === "/slow") return new Response(async function* () { for (let i = 0; i < 200; i++) { yield "tick".repeat(1000); await Bun.sleep(5); } } as any);
    if (path === "/large") return new Response("z".repeat(3_000_000));
    if (path === "/cut") return new Response(new ReadableStream({ async pull(it) { it.enqueue("a"); await Bun.sleep(5); it.error(new Error("server")); } }));
    if (path === "/gzip") return new Response(gzipSync("packed"), { headers: { "content-encoding": "gzip" } });
    if (path === "/bad") return new Response("no gzip", { headers: { "content-encoding": "gzip" } });
    return new Response(`${request.method} ${request.headers.get("content-encoding")} ${(await request.arrayBuffer()).byteLength > 0}`);
  },
});
await run({ AT: `http://127.0.0.1:${server.port}`, OPTIONS: JSON.stringify({ ["com" + "press"]: "gzip" }) });
