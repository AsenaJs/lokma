class Other extends Worker {
  constructor(...all: any[]) {
    super(...(all as [string]));
  }
}
const other = new Other("data:text/javascript,postMessage(typeof Bun.hash)");
other.onmessage = event => {
  console.log(event.data);
  other.terminate();
};
