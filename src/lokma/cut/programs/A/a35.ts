const form = new FormData();
form.set("a", "ü");
console.log(form.get("a"), [...form.keys()]);
