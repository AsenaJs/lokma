process.on("message", message => {
  console.log("child got", message);
  process.send({ up: true }, () => process.disconnect());
});
