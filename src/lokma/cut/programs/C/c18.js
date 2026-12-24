process.on("message", message => {
  console.log("child got", message);
  process.send({ serves: false });
});
