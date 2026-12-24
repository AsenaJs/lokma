import fs from "node:fs";
const folder = fs.mkdtempSync("/tmp/lokma-cut-");
const file = folder + "/a";
fs.writeFileSync(file, "1");
fs.watchFile(file, { interval: 20 }, (now, before) => {
  console.log(now.size, before.size);
  fs.unwatchFile(file);
  fs.rmSync(folder, { recursive: true });
});
setTimeout(() => fs.writeFileSync(file, "123"), 80);
