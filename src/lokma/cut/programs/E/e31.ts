const name = atob("Zm9ybURhdGE=");
const answer: any = new Response(new URLSearchParams({ a: "1" }));
console.log([...(await answer[name]())]);
