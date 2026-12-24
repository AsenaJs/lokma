function Mark(_: unknown, __: string): any {}
class Service {
  @Mark
  run(text: string) {
    return text;
  }
}
console.log(new Service().run("ran"));
