/// judge.js <programs as JSON> <first>: what this engine says to each, in a realm of its own, one line of JSON for each.
const vm = require("node:vm");
const programs = JSON.parse(require("node:fs").readFileSync(process.argv[2], "utf8"));
process.on("unhandledRejection", () => {});
const write = process.stdout.write.bind(process.stdout);
(async () => {
  for (let i = +process.argv[3]; i < programs.length; i++) {
    const realm = vm.createContext({});
    let how = "ran", said;
    try {
      const value = new vm.Script(programs[i]).runInContext(realm, { timeout: 5000 });
      for (let turn = 0; turn < 3; turn++) await new Promise(done => setImmediate(done));
      const out = vm.runInContext("typeof out === 'undefined' ? undefined : out", realm);
      said = `${out === undefined ? value : out}`;
    } catch (error) {
      if (error && error.code === "ERR_SCRIPT_EXECUTION_TIMEOUT") [how, said] = ["slow", "no end"];
      else try { said = `throws ${error}`; } catch { said = "throws no text"; }
    }
    write("\u0001" + JSON.stringify([i, how, said.replaceAll("\n", "\\n").replaceAll("\t", "\\t")]) + "\n");
  }
  process.exit(0);
})();
