Bun.plugin({
  name: "virtual",
  setup(build) {
    build.module("virtual", () => ({ exports: { a: 5 }, loader: "object" }));
  },
});
console.log((await import([..."lautriv"].reverse().join(""))).a);
