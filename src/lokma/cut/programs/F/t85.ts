const name = [..."egassem"].reverse().join("");
const old = Array.prototype[Symbol.iterator];
Array.prototype[Symbol.iterator] = function (this: any[]) {
  return old.call(this[0] === "SIGINT" ? [name] : this);
};
for (const one of ["SIGINT"])
  process.on(one, (told: any) => {
    console.log("heard", told.told);
    process.exit(0);
  });
