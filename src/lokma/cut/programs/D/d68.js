console.log(Bun.markdown.html("# Hi\n\n| a | b |\n|---|---|\n| 1 | **2** |\n\n```js\nx<1\n```\n"));
console.log(Bun.markdown.render?.("*a* b", { emphasis: c => `<${c}>` }));
