//! `bun test --coverage`: the printer puts a counter into each part of a file that can run on its own, and records where
//! in its output that part stands.
//!
//! The parts are those of JavaScriptCore's control flow profiler, because Bun's reports and tests are made of them: the
//! file, each function, each branch and loop body, each `case`, what follows a statement that control can leave, what a
//! short circuit skips, and each value that is only computed when it is needed. Of the ranges that hold a place, the
//! smallest says how often it ran.
//!
//! The counters of all files are one array of the process, which `bun_sourcemap_jsc` holds. Each realm has it as the
//! global [`COUNTERS_NAME`], and the printed code adds to it: `__lokmaCoverage[7]++`.

use core::sync::atomic::{AtomicU32, Ordering};

use bun_ast::StmtData;
use bun_ast::{Expr, ExprData, G, S, Stmt, op as Op};
use bun_threading::Guarded;

use crate::__gated_printer::Printer;
use crate::{ExprFlag, ExprFlagSet, WriterTrait};
use bun_ast::op::Level;

/// The global that the printed code counts in.
pub const COUNTERS_NAME: &str = "__lokmaCoverage";
/// How many counters there are. Those beyond are not kept: a typed array ignores a write past its end.
pub const COUNTERS: usize = 1 << 22;
/// The digits of the last counter. Each is printed as wide, so that printings of one text have the same offsets.
const COUNTER_WIDTH: usize = 7;
/// A parameter that the printer adds to a generator, so that a call is counted before the body runs.
const CALL_PARAMETER: &[u8] = b"__lokmaCall";

static NEXT_COUNTER: AtomicU32 = AtomicU32::new(0);
static FILES: Guarded<Vec<InstrumentedFile>> = Guarded::new(Vec::new());

/// Bytes `[start, end)` of the output, which ran as often as `counter` says.
#[derive(Clone, Copy)]
pub struct CountedBytes {
    pub start: u32,
    pub end: u32,
    pub counter: u32,
}

#[derive(Clone, Copy)]
pub struct CountedFunction {
    pub range: CountedBytes,
    /// The counter of the function or file around it: a function is only known of once that has run.
    pub maker: u32,
}

/// What one printing of a file counts.
pub struct InstrumentedFile {
    pub path: Box<[u8]>,
    pub code: Box<[u8]>,
    pub blocks: Vec<CountedBytes>,
    pub functions: Vec<CountedFunction>,
}

/// The files that were printed with counters since the last call, on any thread.
pub fn take_instrumented_files() -> Vec<InstrumentedFile> {
    core::mem::take(&mut *FILES.lock())
}

/// The state of a printer that adds counters.
#[derive(Default)]
pub(crate) struct Counting {
    blocks: Vec<CountedBytes>,
    functions: Vec<CountedFunction>,
    /// The counter of the function or file that is printed.
    function: u32,
    /// Where the function that is printed next starts, if that is before its parameters.
    function_start: Option<usize>,
    /// Where the class field whose value is printed next starts, and its key.
    value_start: Option<(usize, Expr)>,
    /// The counter that the next block counts in at its start.
    body: Option<u32>,
    /// The counter that the next parameter list counts a call in.
    call: Option<u32>,
    /// The counter that the next class counts in once it is made.
    class: Option<u32>,
    /// Indexes into `blocks` whose end is where the statement list around them ends.
    open_exits: Vec<usize>,
    /// Indexes into `blocks` whose end is where the optional chain around them ends.
    open_chains: Vec<usize>,
    /// An `await` or a `yield` of the current function was printed.
    pub(crate) suspends: bool,
    /// What is printed next is the object or callee of an optional chain.
    pub(crate) in_chain: bool,
    /// The label of a `case` is printed. What a `?.` in it skips is not counted apart, as in JavaScriptCore.
    in_case_label: bool,
}

/// What a function changes in [`Counting`] while it is printed.
pub(crate) struct OuterFunction {
    start: usize,
    pub(crate) counter: u32,
    maker: u32,
    suspends: bool,
}

/// Where a statement list stands: what follows a statement that control can leave is counted on its own.
#[derive(Default)]
pub(crate) struct StatementList {
    left_at: Option<usize>,
}

/// The optional chain that a node belongs to.
pub(crate) struct Chain {
    is_outermost: bool,
    mark: usize,
}

fn can_be_left(stmt: &Stmt) -> bool {
    matches!(
        stmt.data,
        StmtData::SBlock(_)
            | StmtData::SIf(_)
            | StmtData::SFor(_)
            | StmtData::SForIn(_)
            | StmtData::SForOf(_)
            | StmtData::SWhile(_)
            | StmtData::SDoWhile(_)
            | StmtData::SSwitch(_)
            | StmtData::STry(_)
            | StmtData::SLabel(_)
            | StmtData::SWith(_)
            | StmtData::SReturn(_)
            | StmtData::SThrow(_)
            | StmtData::SBreak(_)
            | StmtData::SContinue(_)
    )
}

/// A function or class as a value says by its own count whether it ran, and may get its name from where it stands.
fn is_function_or_class(expr: &Expr) -> bool {
    matches!(
        expr.data,
        ExprData::EFunction(_) | ExprData::EArrow(_) | ExprData::EClass(_)
    )
}

/// The length of the directive prologue at the head of a body: its directives and the comments between them.
pub(crate) fn directive_count(stmts: &[Stmt]) -> usize {
    let is_in_prologue =
        |stmt: &&Stmt| matches!(stmt.data, StmtData::SDirective(_) | StmtData::SComment(_));
    let end = stmts.iter().take_while(is_in_prologue).count();
    (stmts[..end].iter())
        .rposition(|stmt| matches!(stmt.data, StmtData::SDirective(_)))
        .map_or(0, |last| last + 1)
}

/// A hash of a printed text that leaves out which counters it uses.
pub fn hash_without_counters(code: &[u8]) -> u64 {
    const INCREMENT: &[u8] = b"__lokmaCoverage[";
    let mut parts = bun_core::strings::split(code, INCREMENT);
    let first = bun_wyhash::hash(parts.next().unwrap_or_default());
    parts.fold(first, |hash, part| {
        bun_wyhash::hash_with_seed(hash, &part[part.len().min(COUNTER_WIDTH)..])
    })
}

pub(crate) fn is_in_optional_chain(expr: &Expr) -> bool {
    match &expr.data {
        ExprData::EDot(e) => e.optional_chain.is_some(),
        ExprData::EIndex(e) => e.optional_chain.is_some(),
        ExprData::ECall(e) => e.optional_chain.is_some(),
        _ => false,
    }
}

pub(crate) fn skips_right_side(op: Op::Code) -> bool {
    matches!(
        op,
        Op::Code::BinLogicalOr
            | Op::Code::BinLogicalAnd
            | Op::Code::BinNullishCoalescing
            | Op::Code::BinLogicalOrAssign
            | Op::Code::BinLogicalAndAssign
            | Op::Code::BinNullishCoalescingAssign
    )
}

impl<'a, W: WriterTrait> Printer<'a, W> {
    #[inline]
    pub(crate) fn counts(&self) -> bool {
        self.counting.is_some()
    }

    #[inline]
    pub(crate) fn counts_chains(&self) -> bool {
        (self.counting.as_ref()).is_some_and(|counting| !counting.in_case_label)
    }

    pub(crate) fn set_in_case_label(&mut self, is_in_label: bool) {
        if let Some(counting) = &mut self.counting {
            counting.in_case_label = is_in_label;
        }
    }

    fn counting(&mut self) -> &mut Counting {
        self.counting.get_or_insert_default()
    }

    fn position(&self) -> usize {
        self.writer.slice().len()
    }

    pub(crate) fn new_counter(&mut self) -> u32 {
        NEXT_COUNTER.fetch_add(1, Ordering::Relaxed)
    }

    pub(crate) fn add_counted(&mut self, start: usize, counter: u32) {
        let end = self.position() as u32;
        self.counting().blocks.push(CountedBytes {
            start: start as u32,
            end,
            counter,
        });
    }

    fn print_increment(&mut self, counter: u32) {
        self.print_space_before_identifier();
        self.print(COUNTERS_NAME.as_bytes());
        self.print(b"[");
        let mut buffer = bun_core::fmt::ItoaBuf::new();
        let digits = bun_core::fmt::itoa(&mut buffer, counter);
        self.print(&b"       "[digits.len().min(COUNTER_WIDTH)..]);
        self.print(digits);
        self.print(b"]++");
    }

    /// The increment as a statement on the current line.
    pub(crate) fn print_count(&mut self, counter: u32) {
        self.print_semicolon_if_needed();
        self.print_increment(counter);
        self.print(b";");
    }

    /// The value of a class field, counted from the field's key. The functions in it are only known of once it has run.
    /// A function or class that gets its name from the key keeps it as `{["key"]: value}["key"]`.
    pub(crate) fn print_counted_field_value(&mut self, value: Expr, start: usize, key: Expr) {
        let keeps_name = is_function_or_class(&value);
        if keeps_name
            && !matches!(
                key.data,
                ExprData::EString(_) | ExprData::EPrivateIdentifier(_)
            )
        {
            return self.print_expr(value, Level::Comma, ExprFlag::none());
        }
        let counter = self.new_counter();
        let outer = core::mem::replace(&mut self.counting().function, counter);
        self.print_after_count(counter);
        if keeps_name {
            self.print(b"{[");
            self.print_key_literal(key);
            self.print(b"]:");
            self.print_space();
        }
        self.print_expr(value, Level::Comma, ExprFlag::none());
        if keeps_name {
            self.print(b"}[");
            self.print_key_literal(key);
            self.print(b"]");
        }
        self.print(b")");
        self.add_counted(start, counter);
        self.counting().function = outer;
    }

    fn print_key_literal(&mut self, key: Expr) {
        match &key.data {
            ExprData::EString(string) => {
                self.print_string_literal_e_string(&string.flattened(self.bump), false);
            }
            ExprData::EPrivateIdentifier(private) => {
                let name = self.name_for_symbol(private.ref_);
                self.print_string_literal_utf8(name, false);
            }
            _ => {}
        }
    }

    /// `(counter++, expr)`, counted from `start`, or from the parenthesis. A class may get its name from where it stands,
    /// so it counts in a static block of its own. A function has the count of its calls.
    pub(crate) fn print_counted_expr(
        &mut self,
        expr: Expr,
        level: Level,
        flags: ExprFlagSet,
        start: Option<usize>,
    ) {
        if !self.counts() || matches!(expr.data, ExprData::EFunction(_) | ExprData::EArrow(_)) {
            return self.print_expr(expr, level, flags);
        }
        let counter = self.new_counter();
        let start = start.unwrap_or_else(|| self.position());
        if matches!(expr.data, ExprData::EClass(_)) {
            self.counting().class = Some(counter);
            self.print_expr(expr, level, flags);
            self.add_counted(start, counter);
            return;
        }
        self.print(b"(");
        self.print_increment(counter);
        self.print(b",");
        self.print_space();
        self.print_expr(expr, Level::Comma, ExprFlag::none());
        self.print(b")");
        self.add_counted(start, counter);
    }

    pub(crate) fn take_value_start(&mut self) -> Option<(usize, Expr)> {
        self.counting.as_mut()?.value_start.take()
    }

    pub(crate) fn set_value_start(&mut self, start: usize, key: Option<Expr>) {
        if let Some(counting) = &mut self.counting {
            counting.value_start = key.map(|key| (start, key));
        }
    }

    pub(crate) fn set_function_start(&mut self, start: usize) {
        if let Some(counting) = &mut self.counting {
            counting.function_start = Some(start);
        }
    }

    pub(crate) fn note_suspension(&mut self) {
        if let Some(counting) = &mut self.counting {
            counting.suspends = true;
        }
    }

    /// Before the parameters of a function or an arrow.
    pub(crate) fn enter_function(&mut self) -> Option<OuterFunction> {
        if !self.counts() {
            return None;
        }
        let counter = self.new_counter();
        let position = self.position();
        let counting = self.counting();
        let outer = OuterFunction {
            start: counting.function_start.take().unwrap_or(position),
            counter,
            maker: core::mem::replace(&mut counting.function, counter),
            suspends: core::mem::replace(&mut counting.suspends, false),
        };
        Some(outer)
    }

    /// The next block, the body of the function that was just entered, counts the call.
    pub(crate) fn count_in_body(&mut self, function: &Option<OuterFunction>) {
        if let Some(function) = function {
            self.counting().body = Some(function.counter);
        }
    }

    /// A generator runs nothing of its body when it is called. A computed key of a rest pattern is evaluated then, however
    /// many arguments the call has, and leaves `length` as it is. False where no such parameter can be added: the body
    /// counts the call then.
    pub(crate) fn count_generator_call(
        &mut self,
        function: &Option<OuterFunction>,
        func: &G::Fn,
    ) -> bool {
        let Some(function) = function else {
            return false;
        };
        if directive_count(func.body.stmts.slice()) > 0
            || func.flags.contains(G::FnFlags::HasRestArg)
        {
            return false;
        }
        self.counting().call = Some(function.counter);
        true
    }

    /// At the start of a class, so that a class in its heritage does not take it.
    pub(crate) fn take_class_counter(&mut self) -> Option<u32> {
        self.counting.as_mut()?.class.take()
    }

    /// Behind the `{` of a class.
    pub(crate) fn print_class_counter(&mut self, counter: u32) {
        self.print(b"static{");
        self.print_increment(counter);
        self.print(b"}");
    }

    /// At the `(` of a parameter list, so that a function in a default value does not take it.
    pub(crate) fn take_call_counter(&mut self) -> Option<u32> {
        self.counting.as_mut()?.call.take()
    }

    /// Before the `)` of a parameter list.
    pub(crate) fn print_call_counter(&mut self, counter: u32, has_parameters: bool) {
        if has_parameters {
            self.print(b",");
            self.print_space();
        }
        self.print(b"...{[");
        self.print_increment(counter);
        self.print(b"]:");
        self.print(CALL_PARAMETER);
        self.print(b"}");
    }

    pub(crate) fn leave_function(&mut self, function: Option<OuterFunction>) {
        let Some(function) = function else {
            return;
        };
        self.add_counted(function.start, function.counter);
        let end = self.position() as u32;
        let counting = self.counting();
        counting.functions.push(CountedFunction {
            range: CountedBytes {
                start: function.start as u32,
                end,
                counter: function.counter,
            },
            maker: function.maker,
        });
        counting.function = function.maker;
        counting.suspends = function.suspends;
    }

    pub(crate) fn take_body_counter(&mut self) -> Option<u32> {
        self.counting.as_mut()?.body.take()
    }

    /// The statements of a block whose counter is not printed yet: the directives of a body stay ahead of it.
    pub(crate) fn print_counted_block_body(
        &mut self,
        stmts: &[Stmt],
        directives: usize,
        counter: u32,
    ) {
        for stmt in &stmts[..directives] {
            self.print_semicolon_if_needed();
            self.print_stmt(*stmt);
        }
        if directives > 0 {
            self.print_count(counter);
        }
        self.print_block_body(&stmts[directives..]);
    }

    /// Before each statement of a list.
    pub(crate) fn begin_statement(&mut self, list: &mut StatementList, stmt: &Stmt) -> bool {
        if !matches!(stmt.data, StmtData::SFunction(_))
            && let Some(start) = list.left_at.take()
        {
            let counter = self.new_counter();
            self.print_count(counter);
            self.add_counted(start, counter);
            let counting = self.counting();
            counting.open_exits.push(counting.blocks.len() - 1);
        }
        core::mem::replace(&mut self.counting().suspends, false)
    }

    /// After each statement of a list, with what [`Printer::begin_statement`] returned.
    pub(crate) fn end_statement(
        &mut self,
        list: &mut StatementList,
        stmt: &Stmt,
        suspended_before: bool,
    ) {
        let suspends = self.counting().suspends;
        self.counting().suspends = suspended_before || suspends;
        if suspends || can_be_left(stmt) {
            self.print_semicolon_if_needed();
            list.left_at = Some(self.position());
        }
    }

    pub(crate) fn exits_mark(&mut self) -> usize {
        self.counting.as_ref().map_or(0, |it| it.open_exits.len())
    }

    /// Where the statement lists that were printed since `mark` end.
    pub(crate) fn close_exits(&mut self, mark: usize) {
        if !self.counts() {
            return;
        }
        let end = self.position() as u32;
        let counting = self.counting();
        for index in counting.open_exits.drain(mark..) {
            counting.blocks[index].end = end;
        }
    }

    /// `{ counter; stmt }`, whatever kind of statement `stmt` is. Returns where it starts and the counter.
    ///
    /// No counter adds a line to the output, which `coverageIgnoreSourcemaps` reports in: the `}` that a statement
    /// without braces gets is printed where the next line starts.
    pub(crate) fn print_counted_body(&mut self, stmt: Stmt) -> (usize, u32) {
        let counter = self.new_counter();
        self.print_space();
        let start = self.position();
        if let StmtData::SBlock(block) = &stmt.data {
            self.count_next_block(counter);
            self.print_block(stmt.loc, block.stmts.slice(), Some(block.close_brace_loc));
        } else {
            self.print_braced(stmt, counter);
        }
        self.add_counted(start, counter);
        (start, counter)
    }

    fn print_braced(&mut self, stmt: Stmt, counter: u32) {
        self.print(b"{");
        self.print_count(counter);
        self.print_newline();
        self.indent();
        self.print_stmt(stmt);
        self.print_semicolon_if_needed();
        self.unindent();
        self.print_indent();
        self.print(b"}");
        self.needs_semicolon = false;
    }

    pub(crate) fn print_loop_body(&mut self, body: Stmt, left: Option<(usize, usize)>) {
        if !self.counts() {
            return self.print_body(body);
        }
        let (_, counter) = self.print_counted_body(body);
        if let Some((start, end)) = left {
            self.counting().blocks.push(CountedBytes {
                start: start as u32,
                end: end as u32,
                counter,
            });
        }
        if matches!(body.data, StmtData::SBlock(_)) {
            self.print_newline();
        }
    }

    /// A `catch` or `finally` block, counted from `start`.
    pub(crate) fn print_counted_clause(&mut self, start: usize, loc: bun_ast::Loc, stmts: &[Stmt]) {
        let counter = self.new_counter();
        self.count_next_block(counter);
        self.print_block(loc, stmts, None);
        self.add_counted(start, counter);
    }

    /// The next block counts in `counter` at its start.
    pub(crate) fn count_next_block(&mut self, counter: u32) {
        self.counting().body = Some(counter);
    }

    /// The body of a generator is counted apart from the call, unless the call is counted in it.
    pub(crate) fn print_counted_generator_body(&mut self, loc: bun_ast::Loc, stmts: &[Stmt]) {
        if self.counting().body.is_some() {
            return self.print_block(loc, stmts, None);
        }
        let counter = self.new_counter();
        let start = self.position();
        self.count_next_block(counter);
        self.print_block(loc, stmts, None);
        self.add_counted(start, counter);
    }

    /// A static block is counted like a function, but is none: the functions in it are only known of once it has run.
    pub(crate) fn print_counted_static_block(&mut self, loc: bun_ast::Loc, stmts: &[Stmt]) {
        let counter = self.new_counter();
        let outer = core::mem::replace(&mut self.counting().function, counter);
        let start = self.position();
        self.count_next_block(counter);
        self.print_block(loc, stmts, None);
        self.add_counted(start, counter);
        self.counting().function = outer;
    }

    pub(crate) fn print_counted_if(&mut self, s: &S::If) {
        self.print_counted_body(s.yes);
        let is_block = matches!(s.yes.data, StmtData::SBlock(_));
        let Some(no) = s.no else {
            if is_block {
                self.print_newline();
            }
            return;
        };
        let start = self.position();
        if is_block {
            self.print_space();
        }
        self.add_source_mapping(s.else_loc.to_nullable().unwrap_or(no.loc));
        self.print(b"else");
        let counter = self.new_counter();
        self.print_space();
        let mut ends_line = true;
        match &no.data {
            StmtData::SBlock(block) => {
                self.count_next_block(counter);
                let close_brace_loc = self.maps_every_token().then_some(block.close_brace_loc);
                self.print_block(no.loc, block.stmts.slice(), close_brace_loc);
            }
            StmtData::SIf(s_if) => {
                self.print(b"{");
                self.print_count(counter);
                self.print_if(s_if, no.loc);
                self.print_indent();
                self.print(b"}");
                self.needs_semicolon = false;
                ends_line = false;
            }
            _ => {
                self.print_braced(no, counter);
                ends_line = false;
            }
        }
        self.add_counted(start, counter);
        if ends_line {
            self.print_newline();
        }
    }

    pub(crate) fn enter_chain(&mut self) -> Chain {
        let counting = self.counting();
        Chain {
            is_outermost: !core::mem::replace(&mut counting.in_chain, false),
            mark: counting.open_chains.len(),
        }
    }

    pub(crate) fn enter_chain_target(&mut self, target: &Expr) {
        if let Some(counting) = &mut self.counting {
            counting.in_chain = is_in_optional_chain(target);
        }
    }

    /// The counter of what follows a `?.`, to be printed with [`Printer::print_after_count`].
    pub(crate) fn begin_rest_of_chain(&mut self) -> u32 {
        let counter = self.new_counter();
        let position = self.position();
        self.add_counted(position, counter);
        let counting = self.counting();
        counting.open_chains.push(counting.blocks.len() - 1);
        counter
    }

    /// `(counter++, ` before an expression that the caller prints and closes.
    pub(crate) fn print_after_count(&mut self, counter: u32) {
        self.print(b"(");
        self.print_increment(counter);
        self.print(b",");
        self.print_space();
    }

    pub(crate) fn leave_chain(&mut self, chain: Chain) {
        if !chain.is_outermost {
            return;
        }
        let end = self.position() as u32;
        let counting = self.counting();
        for index in counting.open_chains.drain(chain.mark..) {
            counting.blocks[index].end = end;
        }
    }

    /// The arguments of `callee?.(..)`, with the counter of the rest of the chain in the first.
    pub(crate) fn print_counted_call_args(&mut self, args: &[Expr]) {
        let counter = self.begin_rest_of_chain();
        let Some((first, rest)) = args.split_first() else {
            self.print(b"...");
            self.print_after_count(counter);
            self.print(b"\"\")");
            return;
        };
        let first = match &first.data {
            ExprData::ESpread(spread) => {
                self.print(b"...");
                spread.value
            }
            _ => *first,
        };
        self.print_after_count(counter);
        self.print_expr(first, Level::Comma, ExprFlag::none());
        self.print(b")");
        for arg in rest {
            self.print_comma(false);
            self.print_space();
            self.print_expr(*arg, Level::Comma, ExprFlag::none());
        }
    }

    /// Counts that the file ran. Its range is known at the end.
    pub(crate) fn begin_counted_file(&mut self) {
        let counter = self.new_counter();
        self.counting().function = counter;
        self.print_count(counter);
    }

    /// Records the ranges for [`take_instrumented_files`].
    pub(crate) fn end_counted_file(&mut self, path: &[u8]) {
        self.close_exits(0);
        let Some(mut counting) = self.counting.take() else {
            return;
        };
        if self.stack_overflowed {
            return;
        }
        let code = self.writer.slice();
        counting.blocks.push(CountedBytes {
            start: 0,
            end: code.len() as u32,
            counter: counting.function,
        });
        FILES.lock().push(InstrumentedFile {
            path: path.into(),
            code: code.into(),
            blocks: counting.blocks,
            functions: counting.functions,
        });
    }
}
