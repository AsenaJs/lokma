class Odd extends Error {
  get message() {
    throw new RangeError("inside");
  }
}
const ring = new Error("outer");
ring.cause = new AggregateError([ring, new TypeError("second")], "many");
console.log(Bun.inspect(ring).includes("many"));
for (const value of [new Odd(), { [Symbol.for("nodejs.util.inspect.custom")]: () => { throw new Error("printer"); } }]) {
  try {
    console.log(typeof Bun.inspect(value));
  } catch (error) {
    console.log("threw", error.message);
  }
}
Error.prepareStackTrace = () => {
  throw new Error("no trace");
};
try {
  console.log(typeof new Error("a").stack);
} catch (error) {
  console.log("trace", error.message);
}
Error.prepareStackTrace = undefined;
process.on("uncaughtException", (error, origin) => {
  console.log(origin, String(error?.cause?.message ?? error));
  if (origin === "uncaughtException") Promise.reject(new Error("late"));
});
throw new Error("first", { cause: new Error("root") });
