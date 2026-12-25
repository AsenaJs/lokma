const name = [..."egassem"].reverse().join("");
const step = Object.getPrototypeOf([].values());
const old = step.next;
const list = ["SIGUSR2", "SIGUSR1"];
const added: string[] = [];
step.next = function (this: any) {
  const got = old.call(this);
  return String(got.value).startsWith("SIGUSR") ? { done: false, value: name } : got;
};
try {
  for (const one of list)
    try {
      process.on(one, () => {});
      added.push("added");
    } catch (error: any) {
      added.push(error.message);
    }
} finally {
  step.next = old;
}
console.log(added.length, added[1]);
process.exit(0);
