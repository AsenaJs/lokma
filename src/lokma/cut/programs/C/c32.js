const [from, to] = [new BroadcastChannel("a"), new BroadcastChannel("a")];
to.onmessage = async event => {
  console.log(event.data);
  from.close();
  to.close();
  throw new Error("in the handler");
};
from.postMessage({ a: 1 });
