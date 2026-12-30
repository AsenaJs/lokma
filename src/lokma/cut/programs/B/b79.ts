import fs from "node:fs";
Bun.plugin({ name: "one", setup() {} });
const folder = fs.mkdtempSync("/tmp/lokma-cut-");
fs.writeFileSync(folder + "/a.html", "<p>hi</p>");
try {
  const page = (await import(folder + "/a.html")).default;
  console.log(typeof page);
  const server = Bun.serve({ hostname: "127.0.0.1", port: 0, routes: { "/": page } });
  console.log("started");
  server.stop(true);
} catch (error: any) {
  console.log("caught", error.message);
}
fs.rmSync(folder, { recursive: true });
