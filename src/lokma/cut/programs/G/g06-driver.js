import { spawnSync } from "node:child_process";
const [program, ...words] = process.argv.slice(2);
for (const language of ["de_DE.UTF-8", "tr_TR.UTF-8", "C", "ja_JP.UTF-8"]) {
  const { stdout, stderr, status } = spawnSync(program, words, {
    env: { ...process.env, LC_ALL: language, LANG: language },
    encoding: "utf8",
  });
  console.log(language, status, stdout, stderr.includes("left out") ? stderr : "");
}
