const view: any = new (Bun as any).WebView({ backend: { type: "chrome", url: "ws://127.0.0.1:1/x" } });
await view.navigate("data:text/html,x").then(
  () => console.log("came"),
  (error: any) => console.log(error.name),
);
process.exit(0);
