const src = await Bun.stdin.text().catch(() => "");
const sum = new TextEncoder().encode("ğ"); console.log(sum, atob("YQ=="), new Response("x").headers.get("content-type"));
console.log(await new Response("a=1&b=%C4%9F", { headers: { "content-type": "application/x-www-form-urlencoded" } }).formData().then(f => [...f]));
const fd = new FormData(); fd.append("x", "ğ"); fd.append("f", new File(["\ufeffhi"], "a.txt")); const r = new Response(fd); const back = await r.formData(); console.log(back.get("x"), await back.get("f").text());
