function run(call, ...all) {
  return call(...all);
}
console.log(run(Function, "a", "return Bun.hash(a) > 0")("text"));
