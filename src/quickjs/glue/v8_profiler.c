/// The C++ interface of V8 for addons: `v8::CpuProfiler`, on the samples of `profiler.c`.
///
/// Ports `V8CpuProfiler.cpp` and `shim/CpuProfiler.h` of `src/jsc/bindings/v8/`. All running profiles of a thread share
/// one log. It keeps its samples until the last of them is stopped, and each takes those since its own start.

#include "v8.h"

/// `v8::CpuProfilingStatus`.
enum {
    V8_PROFILE_STARTED,
    V8_PROFILE_RUNS_ALREADY,
};

enum {
    V8_PROFILE_DEFAULT_INTERVAL_US = 1000,
};

/// `v8::CpuProfileNode::LineTick`.
typedef struct V8LineTick {
    int line;
    int column;
    unsigned hits;
} V8LineTick;

/// `v8::CpuProfileNode`. Line and column count from 1 and are 0 when there is none.
typedef struct V8ProfileNode {
    char *name;
    char *file;
    int line;
    int column;
    int script;
    unsigned hits;
    struct V8ProfileNode **children;
    unsigned child_count;
    V8LineTick *ticks;
    unsigned tick_count;
} V8ProfileNode;

/// `v8::CpuProfile`. The first node is the root.
typedef struct V8Profile {
    char *title;
    V8ProfileNode *nodes;
    size_t node_count;
    uint32_t *samples;
    int64_t *times;
    size_t sample_count;
    int64_t start;
    int64_t end;
} V8Profile;

typedef struct V8Session {
    uint32_t id;
    char *title;
    uint64_t start_ns;
    bool records_samples;
    uint32_t most_samples;
} V8Session;

/// `v8::CpuProfiler`.
typedef struct V8Profiler {
    V8Isolate *isolate;
    int interval_us;
    uint32_t last_id;
    V8Session *sessions;
    size_t count;
    size_t capacity;
} V8Profiler;

/// `v8::CpuProfilingResult`.
typedef struct V8ProfilingResult {
    uint32_t id;
    int status;
} V8ProfilingResult;

static char *v8_copy_text(const char *text)
{
    char *copy = strdup(text);
    if (!copy)
        abort();
    return copy;
}

static ProfilerLog *v8_profile_log(const V8Profiler *profiler)
{
    return &profiler_state(profiler->isolate->runtime->rt)->logs[PROFILER_V8_LOG];
}

/// The node of a sample, under which its hit counts. Code outside of a function is no caller, as in V8's tree.
static uint32_t v8_profile_walk(const ProfilerState *state, const ProfilerLog *log, const ProfilerSample *sample, ProfilerTreeNode **nodes,
    size_t *count, size_t *capacity, ProfilerMap *map)
{
    if (!sample->depth)
        return profiler_tree_child(nodes, count, capacity, map, 0, UINT32_MAX - 1);
    uint32_t node = 0;
    for (size_t i = sample->depth; i-- > 0;) {
        uint32_t function = log->frames[sample->first + i].function;
        if (!node && i && !strcmp(state->names.items[state->functions[function].name], "(module)"))
            continue;
        node = profiler_tree_child(nodes, count, capacity, map, node, function);
    }
    return node;
}

static void v8_profile_tick(ProfilerReport *report, ProfilerTreeNode *node, const ProfilerFrame *top)
{
    const ProfilerFunction *function = &report->state->functions[top->function];
    if (function->is_native || !top->is_placed || top->line <= 0)
        return;
    ProfilerPlace at = profiler_place(report, top->function, top->line, top->column);
    if (at.url != profiler_place(report, top->function, function->line, function->column).url || at.line <= 0)
        return;
    size_t i = 0;
    while (i < node->tick_count && node->ticks[i].line != at.line)
        i++;
    if (i == node->tick_count) {
        node->ticks = profiler_grow(node->ticks, &node->tick_capacity, i + 1, sizeof(*node->ticks));
        node->ticks[node->tick_count++] = (ProfilerTick){ at.line, 0 };
    }
    node->ticks[i].ticks++;
}

/// Turns the tree of the profiler into the nodes that the addon walks over.
static void v8_profile_fill(ProfilerReport *report, V8Profile *profile, const ProfilerTreeNode *nodes, size_t count)
{
    const ProfilerState *state = report->state;
    profile->nodes = profiler_allocate(count, sizeof(*profile->nodes));
    profile->node_count = count;
    for (size_t i = 0; i < count; i++) {
        const ProfilerTreeNode *from = &nodes[i];
        V8ProfileNode *to = &profile->nodes[i];
        const char *name = i ? "(idle)" : "(root)";
        const char *file = "";
        if (from->function < state->function_count) {
            const ProfilerFunction *function = &state->functions[from->function];
            name = state->names.items[function->name];
            if (!function->is_native) {
                ProfilerPlace place = profiler_place(report, from->function, function->line, function->column);
                file = report->strings.items[place.url];
                to->line = place.line > 0 ? place.line : 0;
                to->column = place.line > 0 && place.column > 0 ? place.column : 0;
                to->script = place.url;
            }
        }
        to->name = v8_copy_text(name);
        to->file = v8_copy_text(file);
        to->hits = from->hits;
        for (uint32_t child = from->first_child; child; child = nodes[child].next_sibling)
            to->child_count++;
        to->children = profiler_allocate(to->child_count, sizeof(*to->children));
        size_t next = 0;
        for (uint32_t child = from->first_child; child; child = nodes[child].next_sibling)
            to->children[next++] = &profile->nodes[child];
        to->tick_count = from->tick_count;
        to->ticks = profiler_allocate(from->tick_count, sizeof(*to->ticks));
        for (size_t t = 0; t < from->tick_count; t++)
            to->ticks[t] = (V8LineTick){ .line = from->ticks[t].line, .hits = from->ticks[t].ticks };
    }
}

static V8Profile *v8_profile_make(const V8Profiler *profiler, const V8Session *session)
{
    JSRuntime *rt = profiler->isolate->runtime->rt;
    ProfilerState *state = profiler_state(rt);
    const ProfilerLog *log = v8_profile_log(profiler);
    V8Profile *profile = profiler_allocate(1, sizeof(*profile));
    ProfilerReport report = { .ctx = v8_realm(profiler->isolate), .state = state };
    profiler_intern(&report.strings, "");
    ProfilerMap map = { 0 };
    size_t count = 0, capacity = 0;
    ProfilerTreeNode *nodes = profiler_grow(NULL, &capacity, 1, sizeof(*nodes));
    nodes[count++] = (ProfilerTreeNode){ .function = UINT32_MAX };
    if (session->records_samples) {
        profile->samples = profiler_allocate(log->count, sizeof(*profile->samples));
        profile->times = profiler_allocate(log->count, sizeof(*profile->times));
    }
    for (size_t i = 0; i < log->count; i++) {
        const ProfilerSample *sample = &log->samples[i];
        if (sample->time_ns < session->start_ns)
            continue;
        uint32_t node = v8_profile_walk(state, log, sample, &nodes, &count, &capacity, &map);
        nodes[node].hits++;
        if (sample->depth)
            v8_profile_tick(&report, &nodes[node], &log->frames[sample->first]);
        if (!session->records_samples || profile->sample_count >= session->most_samples)
            continue;
        profile->samples[profile->sample_count] = node;
        profile->times[profile->sample_count++] = sample->time_ns / 1000;
    }
    v8_profile_fill(&report, profile, nodes, count);
    for (size_t i = 0; i < count; i++)
        free(nodes[i].ticks);
    free(nodes);
    profiler_map_free(&map);
    profiler_report_free(&report);
    profile->title = v8_copy_text(session->title);
    profile->start = session->start_ns / 1000;
    profile->end = js__hrtime_ns() / 1000;
    return profile;
}

/// `v8::CpuProfiler::New(v8::Isolate*, v8::CpuProfilingNamingMode, v8::CpuProfilingLoggingMode)`.
V8_EXPORT V8Profiler *_ZN2v811CpuProfiler3NewEPNS_7IsolateENS_22CpuProfilingNamingModeENS_23CpuProfilingLoggingModeE(V8Isolate *isolate,
    int naming, int logging)
{
    V8Profiler *profiler = profiler_allocate(1, sizeof(*profiler));
    profiler->isolate = isolate;
    profiler->interval_us = V8_PROFILE_DEFAULT_INTERVAL_US;
    return profiler;
}

/// Ends the sampling once no profiler of the thread has a session.
static void v8_profile_end(V8Profiler *profiler, size_t index)
{
    free(profiler->sessions[index].title);
    memmove(&profiler->sessions[index], &profiler->sessions[index + 1], sizeof(V8Session) * (profiler->count - index - 1));
    profiler->count--;
    if (--profiler->isolate->running_profiles == 0)
        profiler_log_stop(profiler->isolate->runtime->rt, PROFILER_V8_LOG);
}

/// `v8::CpuProfiler::Dispose()`.
V8_EXPORT void _ZN2v811CpuProfiler7DisposeEv(V8Profiler *this)
{
    while (this->count)
        v8_profile_end(this, this->count - 1);
    free(this->sessions);
    free(this);
}

/// `v8::CpuProfiler::SetSamplingInterval(int)`.
V8_EXPORT void _ZN2v811CpuProfiler19SetSamplingIntervalEi(V8Profiler *this, int interval_us)
{
    this->interval_us = interval_us > 0 ? interval_us : V8_PROFILE_DEFAULT_INTERVAL_US;
}

/// `v8::CpuProfiler::CollectSample(v8::Isolate*, std::optional<unsigned long>)`. The number would name the sample.
V8_EXPORT void _ZN2v811CpuProfiler13CollectSampleEPNS_7IsolateESt8optionalImE(V8Isolate *isolate)
{
    ProfilerState *state = profiler_state(isolate->runtime->rt);
    ProfilerLog *log = &state->logs[PROFILER_V8_LOG];
    if (!log->is_active)
        return;
    ProfilerFrame frames[PROFILER_MOST_FRAMES];
    size_t depth = profiler_capture(v8_realm(isolate), state, frames);
    uint64_t now = js__hrtime_ns();
    profiler_log_add(log, now, now - log->last_ns, frames, depth);
    log->last_ns = now;
    log->last_cpu_ns = profiler_thread_cpu_ns();
}

static char *v8_profile_title(V8Local title)
{
    JSContext *ctx = v8_realm(v8_current());
    const char *text = JS_ToCString(ctx, v8_get(title));
    char *copy = v8_copy_text(text ? text : "");
    JS_FreeCString(ctx, text);
    return copy;
}

static size_t v8_profile_find(const V8Profiler *profiler, const char *title)
{
    size_t i = 0;
    while (i < profiler->count && strcmp(profiler->sessions[i].title, title))
        i++;
    return i;
}

/// `v8::CpuProfiler::Start(v8::Local<v8::String>, v8::CpuProfilingMode, bool, unsigned int)`. A title that runs is not
/// started again.
V8_EXPORT V8ProfilingResult _ZN2v811CpuProfiler5StartENS_5LocalINS_6StringEEENS_16CpuProfilingModeEbj(V8Profiler *this, V8Local title,
    int mode, bool records_samples, unsigned most_samples)
{
    char *name = v8_profile_title(title);
    size_t running = v8_profile_find(this, name);
    if (running < this->count) {
        free(name);
        return (V8ProfilingResult){ this->sessions[running].id, V8_PROFILE_RUNS_ALREADY };
    }
    this->sessions = profiler_grow(this->sessions, &this->capacity, this->count + 1, sizeof(*this->sessions));
    JSRuntime *rt = this->isolate->runtime->rt;
    if (this->isolate->running_profiles++ == 0
        || (uint64_t)this->interval_us * 1000 < profiler_state(rt)->logs[PROFILER_V8_LOG].interval_ns)
        profiler_log_start(rt, PROFILER_V8_LOG, this->interval_us);
    this->sessions[this->count++] = (V8Session){ ++this->last_id, name, js__hrtime_ns(), records_samples, most_samples };
    return (V8ProfilingResult){ this->last_id, V8_PROFILE_STARTED };
}

/// `v8::CpuProfiler::StartProfiling(v8::Local<v8::String>, v8::CpuProfilingMode, bool, unsigned int)`.
V8_EXPORT int _ZN2v811CpuProfiler14StartProfilingENS_5LocalINS_6StringEEENS_16CpuProfilingModeEbj(V8Profiler *this, V8Local title, int mode,
    bool records_samples, unsigned most_samples)
{
    return _ZN2v811CpuProfiler5StartENS_5LocalINS_6StringEEENS_16CpuProfilingModeEbj(this, title, mode, records_samples, most_samples).status;
}

/// `v8::CpuProfiler::StartProfiling(v8::Local<v8::String>, bool)`.
V8_EXPORT int _ZN2v811CpuProfiler14StartProfilingENS_5LocalINS_6StringEEEb(V8Profiler *this, V8Local title, bool records_samples)
{
    return _ZN2v811CpuProfiler5StartENS_5LocalINS_6StringEEENS_16CpuProfilingModeEbj(this, title, 0, records_samples, UINT32_MAX).status;
}

static V8Profile *v8_profile_stop(V8Profiler *profiler, size_t index)
{
    if (index >= profiler->count)
        return NULL;
    V8Profile *profile = v8_profile_make(profiler, &profiler->sessions[index]);
    v8_profile_end(profiler, index);
    return profile;
}

/// `v8::CpuProfiler::Stop(unsigned int)`: null for a number that does not run.
V8_EXPORT V8Profile *_ZN2v811CpuProfiler4StopEj(V8Profiler *this, uint32_t id)
{
    size_t i = 0;
    while (i < this->count && this->sessions[i].id != id)
        i++;
    return v8_profile_stop(this, i);
}

/// `v8::CpuProfiler::StopProfiling(v8::Local<v8::String>)`: an empty title is the one that was started last.
V8_EXPORT V8Profile *_ZN2v811CpuProfiler13StopProfilingENS_5LocalINS_6StringEEE(V8Profiler *this, V8Local title)
{
    char *name = v8_profile_title(title);
    size_t index = *name || !this->count ? v8_profile_find(this, name) : this->count - 1;
    free(name);
    return v8_profile_stop(this, index);
}

/// `v8::CpuProfile::Delete()`.
V8_EXPORT void _ZN2v810CpuProfile6DeleteEv(V8Profile *this)
{
    for (size_t i = 0; i < this->node_count; i++) {
        free(this->nodes[i].name);
        free(this->nodes[i].file);
        free(this->nodes[i].children);
        free(this->nodes[i].ticks);
    }
    free(this->nodes);
    free(this->samples);
    free(this->times);
    free(this->title);
    free(this);
}

static V8Local v8_profile_text(const char *text)
{
    V8Isolate *isolate = v8_current();
    JSContext *ctx = v8_realm(isolate);
    V8_UNGATED(ctx);
    return v8_local(isolate, lk_new_utf8(ctx, text, strlen(text)));
}

/// `v8::CpuProfile::GetTitle() const`.
V8_EXPORT V8Local _ZNK2v810CpuProfile8GetTitleEv(const V8Profile *this)
{
    return v8_profile_text(this->title);
}

/// `v8::CpuProfile::GetTopDownRoot() const`.
V8_EXPORT const V8ProfileNode *_ZNK2v810CpuProfile14GetTopDownRootEv(const V8Profile *this)
{
    return this->nodes;
}

/// `v8::CpuProfile::GetSamplesCount() const`.
V8_EXPORT int _ZNK2v810CpuProfile15GetSamplesCountEv(const V8Profile *this)
{
    return this->sample_count;
}

/// `v8::CpuProfile::GetSample(int) const`.
V8_EXPORT const V8ProfileNode *_ZNK2v810CpuProfile9GetSampleEi(const V8Profile *this, int index)
{
    return index >= 0 && (size_t)index < this->sample_count ? &this->nodes[this->samples[index]] : NULL;
}

/// `v8::CpuProfile::GetSampleTimestamp(int) const`: microseconds.
V8_EXPORT int64_t _ZNK2v810CpuProfile18GetSampleTimestampEi(const V8Profile *this, int index)
{
    return index >= 0 && (size_t)index < this->sample_count ? this->times[index] : 0;
}

/// `v8::CpuProfile::GetStartTime() const`.
V8_EXPORT int64_t _ZNK2v810CpuProfile12GetStartTimeEv(const V8Profile *this)
{
    return this->start;
}

/// `v8::CpuProfile::GetEndTime() const`.
V8_EXPORT int64_t _ZNK2v810CpuProfile10GetEndTimeEv(const V8Profile *this)
{
    return this->end;
}

/// `v8::CpuProfileNode::GetFunctionName() const`.
V8_EXPORT V8Local _ZNK2v814CpuProfileNode15GetFunctionNameEv(const V8ProfileNode *this)
{
    return v8_profile_text(this->name);
}

/// `v8::CpuProfileNode::GetFunctionNameStr() const`.
V8_EXPORT const char *_ZNK2v814CpuProfileNode18GetFunctionNameStrEv(const V8ProfileNode *this)
{
    return this->name;
}

/// `v8::CpuProfileNode::GetScriptId() const`.
V8_EXPORT int _ZNK2v814CpuProfileNode11GetScriptIdEv(const V8ProfileNode *this)
{
    return this->script;
}

/// `v8::CpuProfileNode::GetScriptResourceName() const`.
V8_EXPORT V8Local _ZNK2v814CpuProfileNode21GetScriptResourceNameEv(const V8ProfileNode *this)
{
    return v8_profile_text(this->file);
}

/// `v8::CpuProfileNode::GetScriptResourceNameStr() const`.
V8_EXPORT const char *_ZNK2v814CpuProfileNode24GetScriptResourceNameStrEv(const V8ProfileNode *this)
{
    return this->file;
}

/// `v8::CpuProfileNode::GetLineNumber() const`.
V8_EXPORT int _ZNK2v814CpuProfileNode13GetLineNumberEv(const V8ProfileNode *this)
{
    return this->line;
}

/// `v8::CpuProfileNode::GetColumnNumber() const`.
V8_EXPORT int _ZNK2v814CpuProfileNode15GetColumnNumberEv(const V8ProfileNode *this)
{
    return this->column;
}

/// `v8::CpuProfileNode::GetHitLineCount() const`.
V8_EXPORT unsigned _ZNK2v814CpuProfileNode15GetHitLineCountEv(const V8ProfileNode *this)
{
    return this->tick_count;
}

/// `v8::CpuProfileNode::GetLineTicks(v8::CpuProfileNode::LineTick*, unsigned int) const`.
V8_EXPORT bool _ZNK2v814CpuProfileNode12GetLineTicksEPNS0_8LineTickEj(const V8ProfileNode *this, V8LineTick *ticks, unsigned room)
{
    if (room < this->tick_count)
        return false;
    memcpy(ticks, this->ticks, this->tick_count * sizeof(*ticks));
    return true;
}

/// `v8::CpuProfileNode::GetHitCount() const`.
V8_EXPORT unsigned _ZNK2v814CpuProfileNode11GetHitCountEv(const V8ProfileNode *this)
{
    return this->hits;
}

/// `v8::CpuProfileNode::GetChildrenCount() const`.
V8_EXPORT int _ZNK2v814CpuProfileNode16GetChildrenCountEv(const V8ProfileNode *this)
{
    return this->child_count;
}

/// `v8::CpuProfileNode::GetChild(int) const`.
V8_EXPORT const V8ProfileNode *_ZNK2v814CpuProfileNode8GetChildEi(const V8ProfileNode *this, int index)
{
    return index >= 0 && (unsigned)index < this->child_count ? this->children[index] : NULL;
}
