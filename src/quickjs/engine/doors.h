/// Accessors for engine values, objects, layouts, texts and frames. Use these in
/// operators, the parser, image code, the library and glue to isolate the core layout.
///
/// | | |
/// |---|---|
/// | what is it | `js_class_of`, `js_proto_of`, `js_is_extensible`, `js_is_exotic`, `js_has_flag`, `js_text_kind` |
/// | fields of a class | `js_fields(p, name)`: the member `name` of the class's own part, may be written. A value in it is a WriteBarrier (`write_barrier.h`) |
/// | properties | `js_find_own` finds a place, good until the object changes. Its `attributes` are the `JS_PROP_` of `quickjs.h` with the kind in `JS_PROP_TMASK` |
/// | elements | `js_has_fast_elements` first. `js_elements_as_values` is for reading and may be NULL for a kind without values in a row; writes go through `js_element_set`, `js_elements_append` |
/// | views | `js_view_of`: all at once, good until a script runs |
/// | texts | `js_text_length`, `js_text_is_wide`, `js_text_letters`; one that is made too long and then cut: `js_text_begin`, `js_text_finish`; a value that is a text: `string_rope_get_len`, `js_value_text_is_wide` |
/// | is it as built in | `js_is_untouched` |
/// | ready objects | `js_structure_from_names`, `js_new_with` |
/// | functions that wait | `js_waiting_of`, `js_waiting_function`, `js_waiting_settle` |
/// | class table | `js_class_name`, `js_class_set_call`, `js_class_set_mark`, `js_class_set_exotic` |
/// | the exception | `js_has_exception`, `js_exception_get`, `js_exception_take`, `js_exception_set` |
/// | weak references | `core/weak_keys.c`: `js_weak_key_set`, `js_enter_key` and `js_leave_key` for the records of a map, `js_weak_record_begin` and `js_weak_record_hold` for the host. `js_watch_target`, `js_unwatch_target` where a flag is enough |
/// | the host | `doors_host_today.h`: the counter of stops, bytes that no block holds, a frame of its own, letters of somebody else, a copy of a realm, edges out of structs of C |
/// | errors, tests and modules of the host | `doors_glue_today.h`: the fields of a walk, callers of async functions that wait, one export by its number, a property of a namespace that is tied to a variable late |
/// | a walk that must not come back | `js_seen_begin`, `js_seen_add`, `js_seen_remove`, `js_seen_end` |
///
/// Owned and borrowed: a parameter called `owned` goes over, also when the door fails, unless the door says otherwise. What a door gives back is borrowed, unless its name says `take` or `new`.
///
/// `tools/doors-left.py` lists every place that is not behind a door yet.
#ifndef LOKMA_ENGINE_DOORS_H
#define LOKMA_ENGINE_DOORS_H
#ifndef LOKMA_CORE
#include "doors_today.h"
#include "doors_code_today.h"
#include "doors_host_today.h"
#endif
#endif
