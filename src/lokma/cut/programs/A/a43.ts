Bun.serve({
  port: Number(process.env.PORT),
  fetch: async request => new Response(request.method === "POST" ? String((await request.formData()).get("a")) : "get"),
});
