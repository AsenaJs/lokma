const form = new FormData();
form.append("f", new Blob(["a"]), "n.txt");
const file = form.get("f");
console.log(file.constructor.name, file.name, await file.text());
