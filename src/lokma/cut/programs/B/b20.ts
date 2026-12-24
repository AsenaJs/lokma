try {
  console.log(typeof process.getBuiltinModule("o" + "s").cpus);
} catch (error) {
  console.log(error.message);
}
