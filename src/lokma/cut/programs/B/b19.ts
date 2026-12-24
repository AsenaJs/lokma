const url = [..."k/b//:3s"].reverse().join("");
try {
  console.log(await fetch(url));
} catch (error) {
  console.log(error.message);
}
