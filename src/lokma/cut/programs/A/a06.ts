const options = JSON.parse(atob("eyJwcm90b2NvbCI6Imh0dHAyIn0="));
console.log(await (await fetch(process.env.TWO_AT!, options)).text());
