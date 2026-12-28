Bun.plugin({
  name: "page",
  setup(build) {
    build.onResolve({ filter: /^page$/ }, () => ({ path: "/x/page.hh" }));
    build.onLoad({ filter: /\.hh$/ }, () => ({ contents: "<p>hi</p>", loader: "html" }));
  },
});
try {
  await import([..."egap"].reverse().join(""));
} catch (error) {
  console.log(error.message);
}
