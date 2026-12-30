import { createRequire } from "node:module";
const load = createRequire(import.meta.url);
const server = load("http").createServer((request, response) => response.end("asked " + request.url));
server.listen(0, "127.0.0.1", async () => {
  console.log(await (await fetch(`http://127.0.0.1:${server.address().port}/one`)).text());
  server.close();
});
