process.on("warning", (one: any) => console.log(one.name, one.code, one.message, one.detail));
process.emitWarning("one", { code: "X", detail: "more" });
