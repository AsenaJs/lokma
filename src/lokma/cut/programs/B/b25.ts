const name = [..."relipsnarT"].reverse().join("");
console.log(new Bun[name]({ loader: "ts" }).transformSync("let a: number = 1; export { a }").trim());
