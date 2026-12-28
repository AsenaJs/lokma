const text = '--b\r\nContent-Disposition: form-data; name="f"; filename="a"\r\n\r\nhello\r\n--b--\r\n';
const file: any = (FormData as any).from(text, "b").get("f");
for await (const part of file.stream()) console.log(part.length);
const reader = file.stream().getReader();
console.log((await reader.read()).value.length);
