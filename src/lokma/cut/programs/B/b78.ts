const name = ["bun:test"][0]!;
try {
  console.log(Object.keys(await import(name)).length > 0);
} catch (error: any) {
  console.log("caught", error.message);
}
