const name = ["bun:", "ffi"].join("");
try {
  await import(name);
} catch {}
console.log("goes on");
