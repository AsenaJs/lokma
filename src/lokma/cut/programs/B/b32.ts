const texts = { yaml: "a: 1", toml: "a=1", json: "{\"a\":1}", text: "hi", tsx: "export const a: number = 1" };
Bun.plugin({
  name: "loaders",
  setup(build) {
    build.onResolve({ filter: /^one\./ }, ({ path }) => ({ path: "/x/" + path }));
    for (const loader in texts)
      build.onLoad({ filter: new RegExp("\\." + loader + "$") }, () => ({ contents: texts[loader], loader }));
  },
});
for (const loader in texts) {
  const module = await import("one." + loader);
  console.log(loader, module.a ?? module.default);
}
