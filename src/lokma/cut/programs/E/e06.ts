Bun.serve({
  port: Number(process.env.PORT),
  fetch(request) {
    return new Response(String(Bun.inspect(Object.assign(new Error("why"), { request })).includes("connection")));
  },
});
