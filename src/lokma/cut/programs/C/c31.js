const { port1, port2 } = new MessageChannel();
port2.onmessage = event => {
  console.log(event.data, event.ports.length);
  port2.close();
};
port1.postMessage({ x: /a/g });
