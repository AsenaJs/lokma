const options = JSON.parse(atob("eyJwcmVsb2FkIjpbIm5vZGU6ZnMiXX0="));
try {
  const worker = new Worker("./b67.ts", options);
  worker.onmessage = event => {
    console.log(event.data);
    worker.terminate();
  };
} catch (error: any) {
  console.log("caught", error.message);
}
