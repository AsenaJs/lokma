console.log({ "a-b": 1, "\u00e4": 2, "1x": 3, [Symbol("q")]: 4, "\u{1F600}": 5, "": 6, a: "q\"\n" }, new Map([["x\u0001", 1]]));
console.log("%j", { a: "\ud800" });
