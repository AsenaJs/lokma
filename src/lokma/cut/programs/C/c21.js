const name = "node" + (process.argv.length > 90 ? "" : "js.util.inspect.custom");
console.log({ [Symbol.for(name)]: (depth, options) => options.stylize("x", "string") });
