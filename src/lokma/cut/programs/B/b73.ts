const view: any = new (Bun as any).WebView({ backend: { type: "chrome", path: process.env.AT, url: false } });
await view.navigate("data:text/html,hi");
const shot = await view.screenshot();
console.log((await shot.slice(1).arrayBuffer()).byteLength);
process.exit(0);
