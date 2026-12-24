Bun.serve({
  port: Number(process.env.PORT),
  fetch: (request, server) => (server.upgrade(request) ? undefined : new Response("no")),
  websocket: { perMessageDeflate: true, message: (socket, text) => void socket.send(text, true) },
});
