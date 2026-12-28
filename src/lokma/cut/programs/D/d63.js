import vm from "node:vm";
console.log(vm.runInNewContext("[ 'b', 'ä', 'a' ].sort((x, y) => x.localeCompare(y)).join() + (1234.5).toLocaleString('de') + 'a-b'.split(/-/).length + new Intl.NumberFormat('fr').format(1234.5)"));
