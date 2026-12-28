export default {
  port: Number(process.env.PORT),
  fetch: (request: Request, server: any) => (server.upgrade(request) ? undefined : new Response("no")),
  websocket: { message: (socket: any, text: any) => void socket.send(text) },
};
