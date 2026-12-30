import http2 from "node:http2";
import type { AddressInfo } from "node:net";
import { certificate, run } from "./lib.ts";

const server = http2.createSecureServer({ ...certificate(), allowHTTP1: true });
server.on("request", (request, response) => response.end(`version ${request.httpVersion}`));
await new Promise<void>(done => server.listen(0, "127.0.0.1", done));
await run({
  NODE_TLS_REJECT_UNAUTHORIZED: "0",
  BUN_FEATURE_FLAG_EXPERIMENTAL_HTTP2_CLIENT: "1",
  BUN_FEATURE_FLAG_EXPERIMENTAL_HTTP3_CLIENT: "1",
  TWO_AT: `https://localhost:${(server.address() as AddressInfo).port}`,
});
