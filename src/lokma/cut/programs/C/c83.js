const util = process.binding("util");
console.log(util.isDate(new Date()), util.isRegExp(1));
