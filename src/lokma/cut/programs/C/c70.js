const handlers = {
  message(message) {
    console.log("child got", message);
    process.exit(3);
  },
  exit() {},
};
for (const name in handlers) process.on(name, handlers[name]);
