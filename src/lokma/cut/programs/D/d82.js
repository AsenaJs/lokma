const list = { toString: () => "a" };
console.log("aba".replace(list, "c"), "aba".replaceAll(list, "c"));
