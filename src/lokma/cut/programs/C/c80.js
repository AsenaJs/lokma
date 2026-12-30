const options = JSON.parse(`{"${[..."liated"].reverse().join("")}":{"a":1}}`);
try {
  performance.mark("one", options);
} catch (error) {
  if (!error.message.includes("--keep=")) throw error;
}
console.log("goes on");
