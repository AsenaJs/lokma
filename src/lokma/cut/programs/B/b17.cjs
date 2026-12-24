const fs = require("node:fs");
const folder = fs.mkdtempSync("/tmp/lokma-cut-");
fs.writeFileSync(folder + "/a.js", "");
try {
  console.log(require.resolve("./a", { paths: [folder] }).endsWith("/a.js"));
} catch (error) {
  console.log(error.message);
}
fs.rmSync(folder, { recursive: true });
