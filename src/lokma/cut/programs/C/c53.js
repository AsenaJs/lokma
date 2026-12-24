const root = (function () {
  if (typeof globalThis === "object") return globalThis;
  try {
    return this || new Function("return this")();
  } catch (error) {
    if (typeof window === "object") return window;
  }
})();
console.log(root.crypto.randomUUID().length);
