const compare = ["lo", "ca", "le", "Co", "mp", "are"].join("");
const words = ["b", "a"];
try {
  words.sort((one, other) => one[compare](other));
} catch {}
console.log("done");
