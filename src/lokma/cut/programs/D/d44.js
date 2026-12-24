const R = globalThis["HTMLRewriter"];
console.log(new R().on("a[href^='x']", { element(e) { e.setAttribute("t", e.getAttribute("href")); }, text(t) { if (t.text) t.replace("ğ" + t.text); } }).transform("<a href=x>y</a>"));
console.log(await new HTMLRewriter().on("*", { element(e) { e.append("<b>", { html: true }); } }).transform(new Response("<p>é</p>", { headers: { "content-type": "text/html; charset=iso-8859-1" } })).text());
