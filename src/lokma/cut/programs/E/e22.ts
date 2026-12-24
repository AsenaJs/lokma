const target = new EventTarget();
target.addEventListener("a", event => console.log(event.type, Bun.inspect(event).length > 20));
target.dispatchEvent(new Event("a"));
