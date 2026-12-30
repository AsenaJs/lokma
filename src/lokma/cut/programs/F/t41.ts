process.on("message", (message: any) => (console.log(message.it.subject, message.it.checkHost("localhost"), message.it.toLegacyObject().valid_to), process.exit(0)));
