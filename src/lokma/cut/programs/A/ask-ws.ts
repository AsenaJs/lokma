import { withServer } from "./lib.ts";

await withServer({}, port => {
  const { promise, resolve } = Promise.withResolvers<void>();
  const socket = new WebSocket(`ws://127.0.0.1:${port}/`);
  let left = 2;
  socket.onopen = () => [socket.send("one"), socket.send("y".repeat(3000))];
  socket.onmessage = event => {
    console.log(event.data.length);
    if (--left === 0) (console.log("extensions", socket.extensions), socket.close(1000));
  };
  socket.onclose = event => (console.log("closed", event.code), resolve());
  return promise;
});
