const cmp = Reflect.get(String.prototype, "localeCompare"); console.log(["b", "ä", "a"].sort(Function.prototype.call.bind(cmp)));
