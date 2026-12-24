import fs from "node:fs";
const folder = fs.mkdtempSync("/tmp/lokma-cut-");
fs.mkdirSync(folder + "/s");
const watcher = fs.watch(folder, { recursive: true }, (event, file) => {
  console.log(event, file);
  watcher.close();
  fs.rmSync(folder, { recursive: true });
});
setTimeout(() => fs.writeFileSync(folder + "/s/a", "1"), 50);
