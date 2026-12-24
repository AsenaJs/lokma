const options = JSON.parse(atob("eyJwZXJNZXNzYWdlRGVmbGF0ZSI6dHJ1ZX0="));
Bun.serve({
  port: Number(process.env.PORT),
  fetch: (request, server) => (server.upgrade(request) ? undefined : new Response("no")),
  websocket: { ...options, message: (socket: any, text: any) => void socket.send(text, true) },
});
