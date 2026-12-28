const options = JSON.parse(atob("eyJjb21wcmVzcyI6Imd6aXAifQ=="));
const answer = await fetch(`${process.env.AT}/x`, { method: "POST", body: "x".repeat(5000), ...options });
console.log(answer.status);
process.exit(0);
