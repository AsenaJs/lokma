const date = new Date(1720000000000);
const german = new Intl.DateTimeFormat("de", { hour: "2-digit", hourCycle: "h23" }).format(date);
console.log(parseInt(german) === date.getHours() ? "one hour" : `two: ${german} and ${date.getHours()}`);
console.log(new Intl.DateTimeFormat("en-US").format(date), date.toLocaleString(), (1234.5).toLocaleString(), (1234.5).toLocaleString("de"));
