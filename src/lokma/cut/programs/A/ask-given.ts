import { freePort } from "./lib.ts";

const port = freePort();
const server = Bun.spawn(process.argv.slice(2), { env: { ...process.env, PORT: String(port) }, stdout: "ignore", stderr: "ignore" });
let told = "nobody answers";
for (let left = 100; left && told === "nobody answers"; left--) {
  await Bun.sleep(30);
  told = await fetch(`http://127.0.0.1:${port}/`).then(
    response => response.text(),
    () => told,
  );
}
server.kill();
console.log(told);
