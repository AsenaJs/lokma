try {
  Bun.resolveSync("_nowhere", "/tmp");
} catch (error) {
  console.log(error.name, error.code);
}
