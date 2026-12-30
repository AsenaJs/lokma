import { withServer } from "./lib.ts";

await withServer({ KEY: "exports" }, async port => {
  const response = await fetch(`http://127.0.0.1:${port}/`);
  console.log(response.status, await response.text());
});
