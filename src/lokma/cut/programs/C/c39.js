class Logger {
  constructor(out = console) {
    this.out = out;
  }
  show(rows) {
    this.out.table(rows);
  }
}
new Logger().show([{ a: 1 }]);
