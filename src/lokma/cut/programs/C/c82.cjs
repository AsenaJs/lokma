const vm = require("node:vm");
const made = new vm.SourceTextModule("export default 1");
(async () => {
  await made.link(() => {});
  await made.evaluate();
  const script = new vm.Script('import("one")', { importModuleDynamically: async () => made });
  console.log(typeof (await script.runInThisContext()));
})();
