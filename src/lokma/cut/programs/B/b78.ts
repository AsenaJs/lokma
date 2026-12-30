for (const name of ["bun:test", "bun:test/vitest"]) {
  try {
    console.log(Object.keys(await import(name)).length > 0);
  } catch (error: any) {
    console.log("caught", error.message);
  }
}
