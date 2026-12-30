const options = { cmd: JSON.parse(process.env.RUN) };
options[process.env.IS] = (told, child) => console.log(told);
try {
  await Bun.spawn(options).exited;
} catch (error) {
  console.log(error.message);
}
process.exit(0);
