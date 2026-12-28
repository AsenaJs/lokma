process.on("message", message => {
  console.log("child got", message);
  process.disconnect();
});
