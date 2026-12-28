import { join } from "node:path";
import { withServer } from "./lib.ts";

await withServer({ FILE: join(import.meta.dir, "file.txt") }, async port => {
  const at = `http://127.0.0.1:${port}/`;
  const show = async (response: Response) => console.log(response.status, response.headers.get("content-type"), await response.text());
  await show(await fetch(at));
  await show(await fetch(at, { method: "POST", body: new URLSearchParams({ a: "ü" }) }));
  await show(await fetch(at, { headers: { range: "bytes=0-3" } }));
});
