import fs from "node:fs";
const folder = fs.mkdtempSync("/tmp/lokma-cut-");
fs.writeFileSync(folder + "/a.html", "<p>hi</p>");
try {
  const page = (await import(folder + "/a.html")).default;
  const server = Bun.serve({ hostname: "127.0.0.1", port: 0, routes: { "/": page }, fetch: () => new Response("") });
  console.log((await fetch(server.url)).status);
} catch (error) {
  console.log(error.name);
}
fs.rmSync(folder, { recursive: true });
process.exit(0);
