const show = result => console.log(result.success, result.outputs.map(file => [file.kind, file.loader, file.size > 0].join()).join(" "));
const files = {
  "/in/a.html": "<link rel=stylesheet href=./a.css><script type=module src=./a.ts></script>",
  "/in/a.css": "a { color: red; &:hover { color: blue } }",
  "/in/a.ts": "console.log(1)",
};
show(await Bun.build({ entrypoints: ["/in/a.html"], files }));
