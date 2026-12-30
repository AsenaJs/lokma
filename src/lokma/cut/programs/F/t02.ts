const server = Bun.serve({
  port: Number(process.env.PORT),
  tls: { cert: process.env.ONE, key: process.env.TWO },
  routes: { "/fixed": new Response("x".repeat(70000), { headers: { "x-one": "1" } }), "/file": Bun.file("/etc/services") },
  async fetch(request, server) {
    const path = new URL(request.url).pathname;
    if (path === "/") return new Response("root");
    if (path === "/empty") return new Response(null, { status: 204 });
    if (path === "/away") return Response.redirect("/fixed");
    if (path === "/echo") return new Response(await request.arrayBuffer());
    if (path === "/stream") return new Response(async function* () { yield "one"; await Bun.sleep(5); yield "y".repeat(200000); } as any);
    if (path === "/slow") return new Response(async function* () { for (;;) { yield "tick"; await Bun.sleep(20); } } as any);
    if (path === "/ws" && server.upgrade(request)) return;
    return new Response("none", { status: 404 });
  },
  websocket: { message: (socket, text) => void socket.send("got " + text) },
});
server.timeout;
