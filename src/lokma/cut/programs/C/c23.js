const listen = (target, name, call) => target.on(name, call);
listen(process, "message", message => {
  process.send({ echo: message });
  process.disconnect();
});
