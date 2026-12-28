const key = "constructor";
const object = {};
try {
  console.log(object[key][key]("return 9")());
} catch (error) {
  console.log(error.message);
}
