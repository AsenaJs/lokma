try {
  const view = new Bun.WebView({ backend: { type: "chrome", path: "/_nowhere" } });
  await view.navigate("about:blank");
} catch (error) {
  console.log(error.name);
}
