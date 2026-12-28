class Answer extends Response {
  constructor() {
    super("x", { status: 202 });
  }
}
console.log(new Answer());
