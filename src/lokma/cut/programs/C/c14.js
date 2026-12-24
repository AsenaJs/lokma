const controller = new AbortController();
controller.signal.onabort = async () => {
  throw new Error("in the handler");
};
controller.abort();
console.log("after");
