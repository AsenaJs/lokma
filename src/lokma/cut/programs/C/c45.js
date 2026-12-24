console.log({ [Symbol.for("nodejs.util.inspect.custom")]: (depth, options, inspect) => inspect({ a: 1 }, options) });
