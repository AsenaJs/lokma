console.log(await Response.json({ a: 1 }).json(), Response.error().type, Response.redirect("http://x/", 301).status);
try {
  Response.redirect("http://x/", 200);
} catch (error: any) {
  console.log(error.name);
}
