try {
  process.send({ up: 1 }, {});
} catch (error) {
  console.log(error.code, error.message);
}
process.exit(0);
