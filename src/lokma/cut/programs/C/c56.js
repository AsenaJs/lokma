const body = '--b\r\nContent-Disposition: form-data; name="f"; filename="a.txt"\r\n\r\nhey\r\n--b--\r\n';
const headers = { "content-type": "multipart/form-data; boundary=b" };
const file = (await new Response(body, { headers }).formData()).get("f");
console.log(file.constructor.name, file.name, await file.text());
