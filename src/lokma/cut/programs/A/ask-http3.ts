import { certificate, withServer } from "./lib.ts";

const { cert, key } = certificate();
await withServer({ ONE: cert, TWO: key }, async port => {
  const response = await fetch(`https://localhost:${port}/`, { protocol: "http3", tls: { rejectUnauthorized: false }, signal: AbortSignal.timeout(4000) } as any);
  console.log(response.status, await response.text());
});
