globalThis.messageOf = source => {
  const isStatement = /^(let|const|class|for|with|\{|typeof lateLet|lateConst|new LateClass|if)/.test(source);
  try {
    (0, eval)(`(function () { ${isStatement ? source : `return ${source}`}\n})`).call({});
    return "no error";
  } catch (error) {
    return `${error.name}: ${error.message}`.replaceAll("\n", "\\n");
  }
};
