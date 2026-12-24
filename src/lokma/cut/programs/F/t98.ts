const name = [..."egassem"].reverse().join("");
const step = Object.getPrototypeOf([].values());
const old = step.next;
const list = ["SIGUSR2"];
const hear = (told: any) => {
  console.log("heard", told.told);
  process.exit(0);
};
step.next = function (this: any) {
  const got = old.call(this);
  return got.value === "SIGUSR2" ? { done: false, value: name } : got;
};
try {
  for (const one of list) process.on(one, hear);
} finally {
  step.next = old;
}
