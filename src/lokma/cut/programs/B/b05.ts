const show = result => console.log(result.success, result.outputs.map(file => [file.kind, file.loader, file.size > 0].join()).join(" "));
const files = { "/in/a.ts": "export function a() {\n  const x: number = 1;\n  return x;\n}\n" };
const plugin = {
  name: "one",
  setup(build) {
    build.onResolve({ filter: /^one$/ }, () => ({ path: "/in/one", namespace: "one" }));
    build.onLoad({ filter: /./, namespace: "one" }, () => ({ contents: "export default 1", loader: "js" }));
  },
};
files["/in/a.ts"] = "import one from 'one'; console.log(one)";
show(await Bun.build({ entrypoints: ["/in/a.ts"], files, target: "bun", plugins: [plugin] }));
