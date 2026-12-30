import { open } from "node:fs/promises";
process.on("uncaughtException", error => {
  console.log(error.code, error.name);
  process.exit();
});
await (async () => {
  await open(process.execPath);
})();
for (let round = 0; round < 50; round++) {
  Bun.gc(true);
  await new Promise(resolve => setTimeout(resolve, 20));
}
console.log("nothing came");
