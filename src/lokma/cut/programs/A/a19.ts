const response = await fetch(`${process.env.AT}/away`);
console.log(response.redirected, await response.text());
