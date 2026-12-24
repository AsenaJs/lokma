import cluster from "node:cluster";
const count = Number(process.env.LOKMA_COUNT ?? 0);
if (cluster.isPrimary && count < 3) {
  const worker = cluster.fork({ LOKMA_COUNT: String(count + 1) });
  worker.on("message", message => console.log(message));
  worker.on("exit", code => console.log(code));
} else {
  process.send("hi", () => process.exit(0));
}
