process.on("message", message => {
  console.log(message.it.subject, message.it.ca);
  process.disconnect();
});
