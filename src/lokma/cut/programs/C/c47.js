const target = new EventTarget();
target.addEventListener("x", async () => {
  throw new Error("in the listener");
});
target.dispatchEvent(new Event("x"));
