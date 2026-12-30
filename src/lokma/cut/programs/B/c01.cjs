const { mkdirSync, mkdtempSync, rmSync, writeFileSync } = require("node:fs");
const folder = mkdtempSync("/tmp/lokma-cut-");
const empty = `${folder}/empty`;
mkdirSync(empty);
writeFileSync(`${folder}/there.js`, "");
const ask = take => {
  try {
    return String(take()).replace(folder, "AT");
  } catch (error) {
    return error.code;
  }
};
console.log(ask(() => require.resolve("_nowhere", { paths: [folder] })));
console.log(ask(() => require.resolve("./nowhere", { paths: [empty, folder] })));
console.log(ask(() => require.resolve("./there.js", { paths: [empty, folder] })));
console.log(ask(() => require.resolve("node:fs", { paths: [folder] })), ask(() => require.resolve("fs", { paths: [] })));
console.log(ask(() => require(empty)));
import(empty)
  .catch(error => console.log(error.code))
  .finally(() => rmSync(folder, { recursive: true }));
