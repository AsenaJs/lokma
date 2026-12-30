import { X509Certificate } from "node:crypto";
import { rootCertificates } from "node:tls";
const child = Bun.spawn(process.argv.slice(2), {
  ipc() {},
  serialization: "advanced",
  stdio: ["ignore", "inherit", "inherit"],
  env: { ...process.env, NODE_UNIQUE_ID: "1" },
});
child.send(new X509Certificate(rootCertificates[0]));
const timer = setTimeout(() => child.kill(), 4000);
console.log("exit", await child.exited);
clearTimeout(timer);
process.exit(0);
