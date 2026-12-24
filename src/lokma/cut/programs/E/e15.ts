process.on("uncaughtException", error => {
  console.log(error);
  process.exit(3);
});
throw new Response("thrown");
