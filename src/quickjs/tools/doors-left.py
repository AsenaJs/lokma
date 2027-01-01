"""Every place in the shared half, `glue/`, `wasm/` and `core.c` that reaches into a struct of the engine's core and not through a door of `engine/doors.h`.

usage: python3 tools/doors-left.py [--quick | --engine-wasm] [--count] [--codegen <folder>] [<file below src/quickjs>...]

    --quick     only the engine: 15 seconds, without `glue/`, `wasm/` and `core.c`
    --engine-wasm   the engine including WebAssembly, without glue or core.c
    --count     a number for each file, no places
    --codegen   the folder of the generated headers, needed for the full scan

A line is: file:line, function, struct.field, how it is used. The end is 0 if nothing is left in the files that were named, 1 if something is, 2 if a requested file cannot be checked. The bodies of the doors themselves are not places,
and fields of the realm and the runtime that both cores have are none either: only the names in REALM are.

It reads the syntax tree with libclang, so a macro that hides a field is found where it is used, and a text in a comment is not. What stands behind an `#if` that is off is not seen:
the compilers and the plans are off, because they go with the core.
"""
import argparse
import collections
from ctypes import byref, c_uint
import os
import sys

sys.setrecursionlimit(100000)
sys.dont_write_bytecode = True
home = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))

OPAQUE = set("""JSObject JSShape JSShapeProperty JSProperty JSBirths JSCopiedShape JSShapeHistory JSString JSStringRope JSStringSlice JSStringExternal JSStringIndirect JSVarRef JSStackFrame
JSFunctionBytecode JSAsyncFunctionState JSAsyncFunctionData JSGeneratorData JSAsyncGeneratorData JSForInIterator JSWalk JSClass JSMallocBlockHeader JSMallocState JSArena JSArenaState
JSBlockCache JSStartPages JSStartPage JSGCObjectHeader WriteBarrier""".split())
REALM = set("""current_exception current_stack_frame atom_array atom_hash gc_phase gc_zero_ref_count_list gc_obj_list in_free shape_hash shape_hash_count class_array object_shape array_shape
function_shape regexp_shape regexp_result_shape regexp_proto_shape promise_shape arguments_shape mapped_arguments_shape std_array_prototype std_array_iterator std_promise_then
std_promise_species std_promise_resolve interrupt_counter""".split())
DOORS = {"engine/doors_glue_today.h", "engine/doors.h", "engine/doors_today.h", "engine/doors_code_today.h", "engine/doors_listing_today.h", "engine/doors_texts_today.h", "engine/doors_host_today.h", "engine/write_barrier.h", "engine/bindings_today.h"}


def usage(stack, c):
    K = c.CursorKind
    child = stack[-1]
    storage = child.type.get_canonical().kind
    for parent in reversed(stack[:-1]):
        kind = parent.kind
        if kind in (K.MEMBER_REF_EXPR, K.ARRAY_SUBSCRIPT_EXPR) and storage == c.TypeKind.POINTER:
            return "read"
        if kind in (K.MEMBER_REF_EXPR, K.ARRAY_SUBSCRIPT_EXPR):
            storage = parent.type.get_canonical().kind
        if kind in (K.PAREN_EXPR, K.UNEXPOSED_EXPR, K.MEMBER_REF_EXPR):
            child = parent
            continue
        children = list(parent.get_children())
        first = bool(children) and children[0] == child
        if kind == K.ARRAY_SUBSCRIPT_EXPR and first:
            child = parent
            continue
        words = [token.spelling for token in parent.get_tokens()] if kind in (K.UNARY_OPERATOR, K.BINARY_OPERATOR) else []
        if kind == K.UNARY_OPERATOR:
            return "address" if words[:1] == ["&"] else "write" if words and (words[0] in ("++", "--") or words[-1] in ("++", "--")) else "read"
        if kind == K.BINARY_OPERATOR and first:
            behind = sum(1 for _ in children[0].get_tokens())
            return "write" if words[behind:behind + 1] == ["="] else "read"
        if kind == K.COMPOUND_ASSIGNMENT_OPERATOR and first:
            return "write"
        return "read"
    return "read"


def main():
    parser = argparse.ArgumentParser(allow_abbrev=False, description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--codegen", type=os.path.abspath)
    scope = parser.add_mutually_exclusive_group()
    scope.add_argument("--quick", action="store_true")
    scope.add_argument("--engine-wasm", action="store_true")
    parser.add_argument("--count", action="store_true")
    parser.add_argument("files", nargs="*", type=os.path.normpath)
    args = parser.parse_intermixed_args()
    codegen, quick, only_count, asked = args.codegen, args.quick or args.engine_wasm, args.count, args.files
    if not quick and not codegen:
        parser.error("--codegen <folder> is missing, or --quick for the engine alone")
    try:
        import clang.cindex as c
    except ImportError as error:
        parser.error(f"cannot load the Python clang bindings: {error}")
    operators = getattr(c, "BinaryOperator", None)
    if not hasattr(c.Cursor, "binary_operator") or not all(hasattr(operators, op) for op in ("Add", "Sub", "AddAssign", "SubAssign")):
        parser.error("clang bindings with binary operator support are required")
    K = c.CursorKind
    shared = {f"engine/{row.split(chr(9))[0]}" for row in open(f"{home}/engine/cut.tsv").read().split("\n")[1:] if "\tshared\t" in row}
    os.chdir(home)
    flags = ["-std=gnu17", "-D_GNU_SOURCE", "-funsigned-char", "-ferror-limit=0", "-w", "-I" + os.popen("clang -print-resource-dir").read().strip() + "/include"]
    if args.engine_wasm:
        flags.append("-DLOKMA_WASM")
    if quick:
        text = '#include "engine/quickjs.c"\n'
    else:
        flags += ["-DLOKMA_WASM", f"-I{home}", f"-I{codegen}"]
        text = '#define LOKMA_WASM_HOSTED 1\n#include "core.c"\n' + "".join(f'#include "glue/{name}"\n' for name in sorted(os.listdir("glue")) if name.endswith(".c"))
    try:
        unit = c.Index.create().parse("doors-left.c", args=flags, options=c.TranslationUnit.PARSE_DETAILED_PROCESSING_RECORD, unsaved_files=[("doors-left.c", text)])
    except (c.LibclangError, c.TranslationUnitLoadError) as error:
        parser.error(str(error))
    errors = [str(one) for one in unit.diagnostics if one.severity >= 3]
    if errors:
        parser.error("cannot compile the translation unit:\n" + "\n".join(errors[:5]))

    names = {}
    fields = set()
    for cursor in unit.cursor.get_children():
        if cursor.kind == K.MACRO_DEFINITION and cursor.spelling == "js_fields":
            fields.update((token.location.file.name, token.location.offset) for token in cursor.get_tokens() if token.spelling == "u")
        if cursor.kind == K.TYPEDEF_DECL:
            declared = cursor.underlying_typedef_type.get_canonical().get_declaration()
            if declared.kind in (K.STRUCT_DECL, K.UNION_DECL):
                names.setdefault(declared.hash, cursor.spelling)

    def record(field):
        parent = field.semantic_parent
        while parent.semantic_parent is not None and parent.semantic_parent.kind in (K.STRUCT_DECL, K.UNION_DECL):
            parent = parent.semantic_parent
        name = parent.spelling
        return names.get(parent.hash, "?") if not name or "(" in name else name

    paths = {}

    def eligible(file):
        if file is None:
            return None
        if file.name not in paths:
            path = os.path.relpath(os.path.realpath(file.name), home)
            belongs = path in shared or path == "core.c" or path.startswith(("glue/", "wasm/", "engine/shared/"))
            paths[file.name] = path if belongs and path not in DOORS else None
        return paths[file.name]

    if asked:
        included = {eligible(entry.include) for entry in unit.get_includes()}
        missing = sorted(set(asked) - included)
        if missing:
            parser.error("files outside this scan: " + ", ".join(missing))

    def place_of(cursor):
        return eligible(cursor.location.file)

    left = []
    hidden = 0

    def opaque_field(owner, field):
        return owner in OPAQUE or owner in ("JSContext", "JSRuntime") and field in REALM

    def opaque_value(t):
        t = t.get_canonical()
        while t.kind in (c.TypeKind.CONSTANTARRAY, c.TypeKind.VARIABLEARRAY, c.TypeKind.INCOMPLETEARRAY):
            t = t.element_type.get_canonical()
        if t.kind == c.TypeKind.RECORD:
            declaration = t.get_declaration()
            name = names.get(declaration.hash, declaration.spelling)
            if name in OPAQUE - {"WriteBarrier", "JSWalk"}:
                return name
        return None

    def stride(cursor):
        if cursor.kind == K.ARRAY_SUBSCRIPT_EXPR:
            return opaque_value(cursor.type)
        if cursor.kind == K.UNARY_OPERATOR:
            t = cursor.type.get_canonical()
            if t.kind == c.TypeKind.POINTER:
                owner = opaque_value(t.get_pointee())
                if owner:
                    words = [token.spelling for token in cursor.get_tokens()]
                    if words and (words[0] in ("++", "--") or words[-1] in ("++", "--")):
                        return owner
        if cursor.kind in (K.BINARY_OPERATOR, K.COMPOUND_ASSIGNMENT_OPERATOR):
            if cursor.binary_operator in (operators.Add, operators.Sub, operators.AddAssign, operators.SubAssign):
                for child in cursor.get_children():
                    t = child.type.get_canonical()
                    if t.kind == c.TypeKind.POINTER:
                        return opaque_value(t.get_pointee())
        return None

    def walk(cursor, function, stack):
        nonlocal hidden
        if cursor.kind in (K.ARRAY_SUBSCRIPT_EXPR, K.UNARY_OPERATOR, K.BINARY_OPERATOR, K.COMPOUND_ASSIGNMENT_OPERATOR):
            owner = stride(cursor)
            if owner:
                left.append((place_of(cursor), cursor.location.line, cursor.extent.start.column, function, owner, "stride"))
        if cursor.kind == K.MEMBER_REF_EXPR and cursor.referenced is not None and cursor.referenced.kind == K.FIELD_DECL and cursor.referenced.spelling:
            owner, field = record(cursor.referenced), cursor.referenced.spelling
            inner = stack[-1] if stack else None
            continues = inner is not None and inner.kind == K.MEMBER_REF_EXPR and inner.referenced is not None and inner.referenced.kind == K.FIELD_DECL and record(inner.referenced) == owner
            if opaque_field(owner, field) and not continues:
                start = cursor.extent.start
                if owner == "JSObject" and path_of(cursor, owner).startswith("u.") and through_fields(cursor):
                    hidden += 1
                else:
                    left.append((place_of(cursor), cursor.location.line, start.column, function, f"{owner}.{path_of(cursor, owner)}", usage(stack + [cursor], c)))
        elif cursor.kind in (K.VAR_DECL, K.PARM_DECL, K.UNEXPOSED_EXPR, K.BINARY_OPERATOR):
            owner = opaque_value(cursor.type)
            if owner:
                access = "storage"
                if cursor.kind == K.UNEXPOSED_EXPR:
                    access = "read"
                elif cursor.kind == K.BINARY_OPERATOR:
                    first = next(cursor.get_children(), None)
                    access = usage(stack + [cursor, first], c) if first else "read"
                left.append((place_of(cursor), cursor.location.line, cursor.extent.start.column, function, owner, access))
        elif cursor.kind == K.MEMBER_REF and stack and stack[-1].kind == K.UNEXPOSED_EXPR:
            parent = stack[-1]
            if cursor.referenced is not None and cursor.referenced.kind == K.FIELD_DECL:
                owner, field = record(cursor.referenced), cursor.referenced.spelling
                if field and opaque_field(owner, field):
                    access = "write" if parent.type.get_canonical().kind == c.TypeKind.VOID else "offsetof"
                    left.append((place_of(cursor), cursor.location.line, cursor.extent.start.column, function, f"{owner}.{field}", access))
        elif cursor.kind == K.CXX_UNARY_EXPR:
            for child in cursor.get_children():
                if child.kind == K.TYPE_REF:
                    declarator = next((t.spelling for t in cursor.get_tokens() if t.spelling in ("*", "[", ")")), None)
                    if declarator == "*":
                        break
                name = child.type.get_canonical().get_declaration()
                if name.spelling in OPAQUE - {"WriteBarrier"} or names.get(name.hash) in OPAQUE - {"WriteBarrier", "JSWalk"}:
                    left.append((place_of(cursor), cursor.location.line, cursor.extent.start.column, function, f"{names.get(name.hash) or name.spelling}", "sizeof"))
                break
        for child in cursor.get_children():
            walk(child, function, stack + [cursor])

    def path_of(cursor, owner):
        words = []
        while cursor.kind == K.MEMBER_REF_EXPR and cursor.referenced is not None and record(cursor.referenced) == owner:
            if cursor.referenced.spelling:
                words.insert(0, cursor.referenced.spelling)
            children = list(cursor.get_children())
            if not children:
                break
            cursor = children[0]
            while cursor.kind in (K.UNEXPOSED_EXPR, K.PAREN_EXPR, K.ARRAY_SUBSCRIPT_EXPR):
                children = list(cursor.get_children())
                if not children:
                    break
                cursor = children[0]
        return ".".join(words)

    def through_fields(cursor):
        while cursor.kind in (K.MEMBER_REF_EXPR, K.PAREN_EXPR, K.UNEXPOSED_EXPR, K.ARRAY_SUBSCRIPT_EXPR):
            if cursor.spelling == "u":
                file, offset = c.c_object_p(), c_uint()
                c.conf.lib.clang_getSpellingLocation(cursor.location, byref(file), None, None, byref(offset))
                return bool(file) and (c.File(file).name, offset.value) in fields
            cursor = next(cursor.get_children(), None)
            if cursor is None:
                break
        return False

    for cursor in unit.cursor.get_children():
        path = place_of(cursor)
        if path and (not asked or path in asked) and cursor.kind in (K.FUNCTION_DECL, K.VAR_DECL, K.STATIC_ASSERT):
            walk(cursor, cursor.spelling or "?", [])
    found = sorted(set(left))
    if only_count:
        for path, count in sorted(collections.Counter(one[0] for one in found).items(), key=lambda pair: -pair[1]):
            print(f"{count:5} {path}")
    else:
        for path, line, _, function, field, use in found:
            print(f"{path}:{line}\t{function}\t{field}\t{use}")
    print(f"{len(found)} places are left in {len({one[0] for one in found})} files, {hidden} fields of classes go through js_fields()")
    sys.exit(1 if found else 0)


main()
