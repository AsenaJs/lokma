import http2 from "node:http2";
import type { AddressInfo } from "node:net";
import { brotliCompressSync, gzipSync } from "node:zlib";
import { certificate, run } from "./lib.ts";

const tls = certificate();
const text = "Hällo wörld € 日本 ".repeat(3000);
const packed: Record<string, (bytes: Buffer) => Uint8Array> = { gzip: gzipSync, br: brotliCompressSync, zstd: Bun.zstdCompressSync };
let secure = "";

const fetch = async (request: Request, server: any): Promise<any> => {
  const path = new URL(request.url).pathname.slice(1);
  if (path in packed) return new Response(packed[path]!(Buffer.from(text)), { headers: { "content-encoding": path } });
  if (path === "away") return new Response(null, { status: 302, headers: { location: `${secure}/there` } });
  if (path === "form") return new Response("a=1&b=%C3%BC", { headers: { "content-type": "application/x-www-form-urlencoded" } });
  if (path === "echo") return new Response(await request.text());
  if (path === "ws" && server.upgrade(request)) return;
  return new Response(`path ${path}`);
};
const websocket = { open: (socket: any) => void socket.send("welcome"), message: (socket: any, text: any) => void socket.send(text) };
const plain = Bun.serve({ hostname: "127.0.0.1", port: 0, fetch, websocket });
const safe = Bun.serve({ hostname: "127.0.0.1", port: 0, tls, fetch, websocket });
secure = `https://localhost:${safe.port}`;
const two = http2.createSecureServer({ ...tls, allowHTTP1: true });
two.on("request", (request, response) => response.end(`version ${request.httpVersion}`));
await new Promise<void>(done => two.listen(0, "127.0.0.1", done));
const three = Bun.serve({ hostname: "127.0.0.1", port: 0, tls, http3: true, fetch: () => new Response("three") } as any);
const echo = Bun.listen({ hostname: "127.0.0.1", port: 0, socket: { data: (socket, data) => void socket.write(data) } });

await run({
  NODE_TLS_REJECT_UNAUTHORIZED: "0",
  NODE_NO_WARNINGS: "1",
  AT: `http://127.0.0.1:${plain.port}`,
  WS_AT: `ws://127.0.0.1:${plain.port}/ws`,
  SAFE_AT: secure,
  SAFE_PORT: String(safe.port),
  TWO_AT: `https://localhost:${(two.address() as AddressInfo).port}`,
  THREE_AT: `https://127.0.0.1:${three.port}`,
  ECHO_PORT: String(echo.port),
  CERT: tls.cert,
});
