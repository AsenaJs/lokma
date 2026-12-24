import cluster from "node:cluster";
import http from "node:http";
const depth = Number(process.env.CUT_DEPTH ?? 0);
if (depth > 2) process.exit(9);
if (cluster.isPrimary) {
  const worker = cluster.fork({ CUT_DEPTH: String(depth + 1) });
  worker.on("message", message => {
    console.log(message);
    worker.disconnect();
  });
  cluster.on("exit", (_, code) => console.log("exit", code));
} else {
  http.createServer().listen(0, "127.0.0.1", () => process.send({ up: true }));
}
