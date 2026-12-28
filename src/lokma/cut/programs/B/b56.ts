const generator = Object.getPrototypeOf(function* () {}).constructor;
console.log((() => {}).constructor("return 7")(), [...generator("yield 1")()]);
