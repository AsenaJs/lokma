process.send!({ ready: true });
setTimeout(() => process.exit(0), 100);
