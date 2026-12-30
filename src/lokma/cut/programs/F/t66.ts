process.emitWarning(Object.assign(new Error("one"), { detail: { a: 1 } }));
process.emitWarning(Object.assign(new Error("two"), { detail: "more" }));
