const options = { cmd: JSON.parse(process.env.RUN), serialization: "json" };
options[process.env.IS] = told => console.log(told);
try {
  await Bun.spawn(options).exited;
} catch (error) {
  console.log(error.message);
}
process.exit(0);
