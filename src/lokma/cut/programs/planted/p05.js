try {
  process.getBuiltinModule(["node", "os"].join(":"));
} catch (error) {
  console.log(error.message);
}
