/// The cases of `test/v8/v8.test.ts` that need nothing but the addon, for `prepare.ts`, which runs them on Node, and for
/// `../v8.c`. `run` prints a line with the name in front of each. `test_handle_scope_gc` is not among them: it holds 1 GB.
const cases = [
  "test_v8_native_call",
  "test_v8_primitives",
  ...[
    "[new Map()]",
    "[[]]",
    "[42]",
    "[2 ** 31 - 1]",
    "[2 ** 31]",
    "[-(2 ** 31)]",
    "[-(2 ** 31) - 1]",
    "[2 ** 32 - 1]",
    "[2 ** 32]",
    "[Math.fround(1)]",
    "[123n]",
    "[3.14]",
    "[-0]",
    "['string']",
    "[{}]",
    "[new (class extends Array {})()]",
    "[new Proxy([], {})]",
    "[new Proxy(new Map(), {})]",
    "[(() => { const { proxy, revoke } = Proxy.revocable([], {}); revoke(); return proxy; })()]",
  ].map(values => ["test_v8_value_type_checks", values]),
  "test_v8_number_int",
  "test_v8_number_large_int",
  "test_v8_number_fraction",
  "test_v8_string_ascii",
  "test_v8_string_utf8",
  "test_v8_string_invalid_utf8",
  "test_v8_string_latin1",
  "test_v8_string_write_utf8",
  "test_v8_string_write_utf8_surrogate",
  "test_v8_external",
  "test_v8_strict_equals",
  "test_v8_object",
  "test_v8_object_get_by_key",
  "test_v8_object_get_by_index",
  "test_v8_object_get_set_exceptions",
  "test_v8_array_new",
  "test_v8_array_new_with_length",
  "test_v8_array_new_with_callback",
  "test_v8_array_length",
  "test_v8_array_iterate",
  "test_v8_object_template",
  "test_v8_function_template",
  "test_v8_function_template_set_class_name",
  ["print_values_from_js", "[5.0, true, null, false, 'async meow', {}]"],
  "print_native_function",
  "call_function_with_weird_this_values",
  "call_function_bare_through_closure",
  "test_v8_global",
  "test_many_v8_locals",
  "test_v8_escapable_handle_scope",
  "test_v8_escapable_handle_scope_inline_grants",
  "test_v8_locals_survive_nested_call",
  "test_v8_return_value_from_inner_scope",
  "test_v8_maybe_local",
  "test_v8_integer",
  "test_v8_function_script_origin",
  "test_v8_value_to_int32",
  "test_v8_define_own_property",
  "test_v8_bigint",
  "test_v8_string_from_utf8_literal",
  "test_v8_prototype_template",
  "native_accessor_holder_on_property_access",
  "test_v8_arraybuffer",
  "test_v8_typedarray",
  "test_v8_function_call",
  "test_v8_function_new_instance",
  "test_v8_getfunction_memoized",
  "test_v8_map",
  "test_v8_exception",
  "test_v8_exception_empty_message",
  "test_v8_throw_error_empty_message",
  "test_v8_new_values_with_pending_exception",
  "test_v8_aligned_pointer_in_internal_field",
].map(entry => [entry].flat());

function run(tests, index) {
  const [name, values = "[]"] = cases[index];
  console.log(`### ${name} ${values}`);
  try {
    const failure = tests[name].apply(null, eval(values));
    if (failure) console.log("failed:", failure);
  } catch (error) {
    console.log("threw:", String(error));
  }
}

if (typeof module === "object") module.exports = { cases, run };
