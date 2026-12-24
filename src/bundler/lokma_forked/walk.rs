//! Every expression and every declaration of the tree of one module. A kind of node that Bun adds stops the build here:
//! both matches name all kinds.

use bun_ast::{B, Binding, Expr, G, Ref, Stmt, StmtOrExpr, expr, stmt};

pub(super) trait Visit {
    fn expression(&mut self, expression: Expr);
    /// A name or a pattern that is declared, with what it is bound to.
    fn declaration(&mut self, binding: Binding, value: Option<Expr>);
    /// A `function` statement.
    fn function(&mut self, name: Ref, arguments: &[G::Arg]);
    /// A name that is assigned where no assignment stands: the target of `for (… of …)`.
    fn assigned(&mut self, name: Ref);
}

pub(super) fn statements(statements: &[Stmt], visit: &mut impl Visit) {
    for one in statements {
        statement(one, visit);
    }
}

fn optional(expression: &Option<Expr>, visit: &mut impl Visit) {
    if let Some(expression) = expression {
        walk(expression, visit);
    }
}

fn binding(it: &Binding, value: Option<&Expr>, visit: &mut impl Visit) {
    visit.declaration(*it, value.copied());
    match &it.data {
        B::B::BIdentifier(_) | B::B::BMissing(_) => {}
        B::B::BArray(array) => {
            for item in array.items() {
                binding(&item.binding, None, visit);
                optional(&item.default_value, visit);
            }
        }
        B::B::BObject(object) => {
            for property in object.properties.slice() {
                walk(&property.key, visit);
                binding(&property.value, None, visit);
                optional(&property.default_value, visit);
            }
        }
    }
}

fn function(it: &G::Fn, visit: &mut impl Visit) {
    for argument in it.args.slice() {
        binding(&argument.binding, None, visit);
        optional(&argument.default, visit);
        for decorator in argument.ts_decorators.slice() {
            walk(decorator, visit);
        }
    }
    statements(it.body.stmts.slice(), visit);
}

fn properties(it: &[G::Property], visit: &mut impl Visit) {
    for property in it {
        optional(&property.key, visit);
        optional(&property.value, visit);
        optional(&property.initializer, visit);
        for decorator in property.ts_decorators.slice() {
            walk(decorator, visit);
        }
        if let Some(block) = &property.class_static_block {
            statements(block.stmts.as_slice(), visit);
        }
    }
}

fn class(it: &G::Class, visit: &mut impl Visit) {
    for decorator in it.ts_decorators.slice() {
        walk(decorator, visit);
    }
    optional(&it.extends, visit);
    properties(it.properties.slice(), visit);
}

fn statement(it: &Stmt, visit: &mut impl Visit) {
    use stmt::Data as S;
    match &it.data {
        S::SBlock(s) => statements(s.stmts.slice(), visit),
        S::SClass(s) => class(&s.class, visit),
        S::SDoWhile(s) => {
            statement(&s.body, visit);
            walk(&s.test, visit);
        }
        S::SEnum(s) => {
            for value in s.values.slice() {
                optional(&value.value, visit);
            }
        }
        S::SExportDefault(s) => match &s.value {
            StmtOrExpr::Stmt(inner) => statement(inner, visit),
            StmtOrExpr::Expr(inner) => walk(inner, visit),
        },
        S::SExportEquals(s) => walk(&s.value, visit),
        S::SExpr(s) => walk(&s.value, visit),
        S::SForIn(s) => {
            target(&s.init, visit);
            statement(&s.init, visit);
            walk(&s.value, visit);
            statement(&s.body, visit);
        }
        S::SForOf(s) => {
            target(&s.init, visit);
            statement(&s.init, visit);
            walk(&s.value, visit);
            statement(&s.body, visit);
        }
        S::SFor(s) => {
            if let Some(init) = &s.init {
                statement(init, visit);
            }
            optional(&s.test, visit);
            optional(&s.update, visit);
            statement(&s.body, visit);
        }
        S::SFunction(s) => {
            if let Some(name) = s.func.name {
                visit.function(name.ref_, s.func.args.slice());
            }
            function(&s.func, visit);
        }
        S::SIf(s) => {
            walk(&s.test, visit);
            statement(&s.yes, visit);
            if let Some(no) = &s.no {
                statement(no, visit);
            }
        }
        S::SLabel(s) => statement(&s.stmt, visit),
        S::SLocal(s) => {
            for declaration in s.decls.as_slice() {
                binding(&declaration.binding, declaration.value.as_ref(), visit);
                optional(&declaration.value, visit);
            }
        }
        S::SNamespace(s) => statements(s.stmts.slice(), visit),
        S::SReturn(s) => optional(&s.value, visit),
        S::SSwitch(s) => {
            walk(&s.test, visit);
            for case in s.cases.slice() {
                optional(&case.value, visit);
                statements(case.body.slice(), visit);
            }
        }
        S::SThrow(s) => walk(&s.value, visit),
        S::STry(s) => {
            statements(s.body.slice(), visit);
            if let Some(catch) = &s.catch {
                if let Some(it) = &catch.binding {
                    binding(it, None, visit);
                }
                statements(catch.body.slice(), visit);
            }
            if let Some(finally) = &s.finally {
                statements(finally.stmts.slice(), visit);
            }
        }
        S::SWhile(s) => {
            walk(&s.test, visit);
            statement(&s.body, visit);
        }
        S::SWith(s) => {
            walk(&s.value, visit);
            statement(&s.body, visit);
        }
        S::SBreak(_)
        | S::SComment(_)
        | S::SContinue(_)
        | S::SDirective(_)
        | S::SExportClause(_)
        | S::SExportFrom(_)
        | S::SExportStar(_)
        | S::SImport(_)
        | S::STypeScript(_)
        | S::SEmpty(_)
        | S::SDebugger(_)
        | S::SLazyExport(_) => {}
    }
}

/// The head of a `for … in` or `for … of` that declares nothing.
fn target(it: &Stmt, visit: &mut impl Visit) {
    if let stmt::Data::SExpr(it) = &it.data
        && let expr::Data::EIdentifier(name) = &it.value.data
    {
        visit.assigned(name.ref_);
    }
}

fn walk(it: &Expr, visit: &mut impl Visit) {
    use expr::Data as E;
    visit.expression(*it);
    match &it.data {
        E::EArray(e) => {
            for item in e.items.as_slice() {
                walk(item, visit);
            }
        }
        E::EUnary(e) => walk(&e.value, visit),
        E::EBinary(e) => {
            let mut rights = vec![e.right];
            let mut left = e.left;
            while let E::EBinary(deeper) = left.data {
                visit.expression(left);
                rights.push(deeper.right);
                left = deeper.left;
            }
            walk(&left, visit);
            for right in rights.iter().rev() {
                walk(right, visit);
            }
        }
        E::EClass(e) => class(e, visit),
        E::ENew(e) => {
            walk(&e.target, visit);
            for argument in e.args.as_slice() {
                walk(argument, visit);
            }
        }
        E::EFunction(e) => function(&e.func, visit),
        E::ECall(e) => {
            walk(&e.target, visit);
            for argument in e.args.as_slice() {
                walk(argument, visit);
            }
        }
        E::EDot(e) => walk(&e.target, visit),
        E::EIndex(e) => {
            walk(&e.target, visit);
            walk(&e.index, visit);
        }
        E::EArrow(e) => {
            for argument in e.args.slice() {
                binding(&argument.binding, None, visit);
                optional(&argument.default, visit);
            }
            statements(e.body.stmts.slice(), visit);
        }
        E::EJsxElement(e) => {
            if let Some(tag) = &e.tag {
                walk(tag, visit);
            }
            properties(e.properties.as_slice(), visit);
            for child in e.children.as_slice() {
                walk(child, visit);
            }
        }
        E::EObject(e) => properties(e.properties.as_slice(), visit),
        E::ESpread(e) => walk(&e.value, visit),
        E::ETemplate(e) => {
            if let Some(tag) = &e.tag {
                walk(&tag.expr, visit);
            }
            for part in e.parts.slice() {
                walk(&part.value, visit);
            }
        }
        E::EAwait(e) => walk(&e.value, visit),
        E::EYield(e) => optional(&e.value, visit),
        E::EIf(e) => {
            walk(&e.test, visit);
            walk(&e.yes, visit);
            walk(&e.no, visit);
        }
        E::EImport(e) => {
            walk(&e.expr, visit);
            walk(&e.options, visit);
        }
        E::EInlinedEnum(e) => walk(&e.value, visit),
        E::EObjectJSON(_)
        | E::EArrayJSON(_)
        | E::ERegExp(_)
        | E::EIdentifier(_)
        | E::EImportIdentifier(_)
        | E::EPrivateIdentifier(_)
        | E::ECommonjsExportIdentifier(_)
        | E::EBoolean(_)
        | E::EBranchBoolean(_)
        | E::ENumber(_)
        | E::EBigInt(_)
        | E::EString(_)
        | E::ERequireString(_)
        | E::ERequireResolveString(_)
        | E::ERequireCallTarget
        | E::ERequireResolveCallTarget
        | E::EMissing(_)
        | E::EThis(_)
        | E::ESuper(_)
        | E::ENull(_)
        | E::EUndefined(_)
        | E::ENewTarget(_)
        | E::EImportMeta(_)
        | E::EImportMetaMain(_)
        | E::ERequireMain
        | E::ESpecial(_)
        | E::ENameOfSymbol(_)
        | E::EJsxText(_) => {}
    }
}
