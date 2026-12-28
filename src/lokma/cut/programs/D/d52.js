const t = process.argv[2]; console.log(new Function("it", "return " + t)({ a: "x", b: "Y" }));
