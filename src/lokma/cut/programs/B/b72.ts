try {
  Bun.resolveSync("./_nothing", "/");
} catch (error: any) {
  console.log(error.name);
}
const worker = new Worker(["./_no", "where.js"].join(""));
worker.onerror = (event: any) => {
  event.preventDefault();
  console.log("an error");
  process.exit(0);
};
