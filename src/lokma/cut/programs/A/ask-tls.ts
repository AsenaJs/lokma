import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { certificate, withServer } from "./lib.ts";

const { cert, key } = certificate();
const folder = mkdtempSync(join(tmpdir(), "cut-set-"));
writeFileSync(join(folder, "one"), cert);
writeFileSync(join(folder, "two"), key);
process.on("exit", () => rmSync(folder, { recursive: true }));
const env = { ONE: cert, TWO: key, ONE_FILE: join(folder, "one"), TWO_FILE: join(folder, "two"), DATA: JSON.stringify({ tls: { cert, key } }) };
await withServer(env, async port => {
  const response = await fetch(`https://localhost:${port}/`, { tls: { rejectUnauthorized: false } });
  console.log(response.status, await response.text());
});
