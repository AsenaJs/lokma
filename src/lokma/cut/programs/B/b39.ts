import fs from "node:fs";
const folder = fs.mkdtempSync("/tmp/lokma-cut-");
const watcher = fs.watch(folder, (event, file) => {
  console.log(event, file);
  watcher.close();
  fs.rmSync(folder, { recursive: true });
});
setTimeout(() => fs.writeFileSync(folder + "/a", "1"), 50);
