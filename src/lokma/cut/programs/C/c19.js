const name = "mess" + (process.argv.length > 90 ? "" : "age");
process.on(name, message => {
  console.log("child got", message);
  process.exit(0);
});
