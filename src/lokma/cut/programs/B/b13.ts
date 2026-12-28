try {
  const { expect } = await import("bun:test");
  expect(1).toBe(1);
  console.log("passed");
} catch (error) {
  console.log(error.message);
}
