const name = ["node", "os"].join(":");
try {
  process.getBuiltinModule(name);
} catch {}
console.log("done");
