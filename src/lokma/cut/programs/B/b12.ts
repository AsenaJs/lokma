import { expect } from "bun:test";
try {
  expect(1).toBe(1);
  console.log("passed");
} catch (error) {
  console.log(error.message);
}
