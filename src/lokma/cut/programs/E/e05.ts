Bun.serve({
  port: Number(process.env.PORT),
  fetch(request) {
    console.log(request.method, Bun.inspect(request).split("\n").length > 5);
    return new Response("a");
  },
});
