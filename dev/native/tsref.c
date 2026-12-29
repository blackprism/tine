/*
 * tsref.c (development tools only: tscheck, querycheck, devtest): libtree-sitter, the reference that
 * the Tenor port is compared with. It was the layer between the editor and tree-sitter (spec §9.1)
 * until tine left C (spec §9.6); tine itself never compiles it.
 *
 * libtree-sitter is loaded with dlopen (run with the library of tree-sitter 0.27.1 first on
 * LD_LIBRARY_PATH). A document keeps its own copy of the text in a gap buffer: the tool sends each
 * edit, the parser reads through a callback, and the incremental parse can stop after a time budget
 * and resume at the next call.
 *
 * Every handle given to Tenor is a pointer stored in a uint64; 0 means failure.
 */
#include <dlfcn.h>
#include <pthread.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <signal.h>
#include <regex.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ---------------------------------------------------------------- tree-sitter API subset */

typedef struct TSLanguage TSLanguage;
typedef struct TSParser TSParser;
typedef struct TSTree TSTree;
typedef struct TSQuery TSQuery;
typedef struct TSQueryCursor TSQueryCursor;
typedef struct { uint32_t row; uint32_t column; } TSPoint;
typedef struct { uint32_t context[4]; const void *id; const TSTree *tree; } TSNode;
typedef struct {
    uint32_t start_byte, old_end_byte, new_end_byte;
    TSPoint start_point, old_end_point, new_end_point;
} TSInputEdit;
typedef struct {
    void *payload;
    const char *(*read)(void *payload, uint32_t byte_index, TSPoint position, uint32_t *bytes_read);
    int encoding;
    void *decode;
} TSInput;
typedef struct { void *payload; uint32_t current_byte_offset; bool has_error; } TSParseState;
typedef struct { void *payload; bool (*progress_callback)(TSParseState *state); } TSParseOptions;
typedef struct { TSNode node; uint32_t index; } TSQueryCapture;
typedef struct { uint32_t id; uint16_t pattern_index; uint16_t capture_count; const TSQueryCapture *captures; } TSQueryMatch;
typedef struct { TSPoint start_point; TSPoint end_point; uint32_t start_byte; uint32_t end_byte; } TSRange;
typedef struct { int type; uint32_t value_id; } TSQueryPredicateStep;
typedef struct { const void *tree; const void *id; uint32_t context[3]; } TSTreeCursor;

static struct {
    TSParser *(*parser_new)(void);
    void (*parser_delete)(TSParser *);
    bool (*parser_set_language)(TSParser *, const TSLanguage *);
    void (*parser_reset)(TSParser *);
    TSTree *(*parser_parse_with_options)(TSParser *, const TSTree *, TSInput, TSParseOptions);
    void (*tree_delete)(TSTree *);
    void (*tree_edit)(TSTree *, const TSInputEdit *);
    TSNode (*tree_root_node)(const TSTree *);
    uint32_t (*node_start_byte)(TSNode);
    uint32_t (*node_end_byte)(TSNode);
    TSQuery *(*query_new)(const TSLanguage *, const char *, uint32_t, uint32_t *, int *);
    void (*query_delete)(TSQuery *);
    uint32_t (*query_capture_count)(const TSQuery *);
    uint32_t (*query_pattern_count)(const TSQuery *);
    const char *(*query_capture_name_for_id)(const TSQuery *, uint32_t, uint32_t *);
    const char *(*query_string_value_for_id)(const TSQuery *, uint32_t, uint32_t *);
    const TSQueryPredicateStep *(*query_predicates_for_pattern)(const TSQuery *, uint32_t, uint32_t *);
    TSQueryCursor *(*query_cursor_new)(void);
    void (*query_cursor_delete)(TSQueryCursor *);
    void (*query_cursor_exec)(TSQueryCursor *, const TSQuery *, TSNode);
    bool (*query_cursor_set_byte_range)(TSQueryCursor *, uint32_t, uint32_t);
    bool (*query_cursor_next_capture)(TSQueryCursor *, TSQueryMatch *, uint32_t *);
    bool (*query_cursor_next_match)(TSQueryCursor *, TSQueryMatch *);
    void (*query_cursor_set_match_limit)(TSQueryCursor *, uint32_t);
    bool (*parser_set_included_ranges)(TSParser *, const TSRange *, uint32_t);
    TSPoint (*node_start_point)(TSNode);
    TSPoint (*node_end_point)(TSNode);
    TSNode (*node_parent)(TSNode);
    TSNode (*node_child)(TSNode, uint32_t);
    uint32_t (*node_child_count)(TSNode);
    const char *(*node_type)(TSNode);
    uint16_t (*node_symbol)(TSNode);
    bool (*node_is_named)(TSNode);
    bool (*node_is_missing)(TSNode);
    bool (*node_is_extra)(TSNode);
    bool (*node_is_error)(TSNode);
    bool (*node_has_error)(TSNode);
    bool (*node_is_null)(TSNode);
    bool (*node_eq)(TSNode, TSNode);
    TSNode (*node_descendant_for_byte_range)(TSNode, uint32_t, uint32_t);
    char *(*node_string)(TSNode);
    const char *(*language_symbol_name)(const TSLanguage *, uint16_t);
    uint32_t (*language_symbol_count)(const TSLanguage *);
    TSTreeCursor (*tree_cursor_new)(TSNode);
    void (*tree_cursor_delete)(TSTreeCursor *);
    bool (*tree_cursor_goto_first_child)(TSTreeCursor *);
    bool (*tree_cursor_goto_next_sibling)(TSTreeCursor *);
    bool (*tree_cursor_goto_parent)(TSTreeCursor *);
    TSNode (*tree_cursor_current_node)(const TSTreeCursor *);
    uint16_t (*tree_cursor_current_field_id)(const TSTreeCursor *);
    uint32_t (*node_descendant_count)(TSNode);
    int (*language_symbol_type)(const TSLanguage *, uint16_t);
    uint32_t (*language_field_count)(const TSLanguage *);
    const char *(*language_field_name_for_id)(const TSLanguage *, uint16_t);
    uint16_t (*language_symbol_for_name)(const TSLanguage *, const char *, uint32_t, bool);
    /* Optional (tree-sitter 0.25): NULL with an older library. */
    const uint16_t *(*language_subtypes)(const TSLanguage *, uint16_t, uint32_t *);
} ts;

static void *ts_lib = NULL;

/* Loads libtree-sitter. Returns 1 when it is usable. */
/*
 * A language server that dies while the editor writes to it must not kill the editor with SIGPIPE:
 * once ignored, the write fails with EPIPE and the client marks the server as failed.
 */
int32_t tsx_ignore_sigpipe(int32_t unused) {
    (void) unused;
    signal(SIGPIPE, SIG_IGN);
    return 0;
}

/*
 * Live bytes allocated by libtree-sitter (parsers, trees, queries, cursors), counted when the
 * environment has TINE_TS_MEMORY=1 (the benches compare it with the Tenor port); 0 otherwise.
 */
static uint64_t ts_live = 0;

static void *count_malloc(size_t n) {
    void *p = malloc(n);
    if (p != NULL) {
        __atomic_fetch_add(&ts_live, malloc_usable_size(p), __ATOMIC_RELAXED);
    }
    return p;
}

static void *count_calloc(size_t n, size_t size) {
    void *p = calloc(n, size);
    if (p != NULL) {
        __atomic_fetch_add(&ts_live, malloc_usable_size(p), __ATOMIC_RELAXED);
    }
    return p;
}

static void *count_realloc(void *old, size_t n) {
    size_t before = old == NULL ? 0 : malloc_usable_size(old);
    void *p = realloc(old, n);
    if (p != NULL || n == 0) {
        __atomic_fetch_sub(&ts_live, before, __ATOMIC_RELAXED);
        if (p != NULL) {
            __atomic_fetch_add(&ts_live, malloc_usable_size(p), __ATOMIC_RELAXED);
        }
    }
    return p;
}

static void count_free(void *p) {
    if (p != NULL) {
        __atomic_fetch_sub(&ts_live, malloc_usable_size(p), __ATOMIC_RELAXED);
        free(p);
    }
}

/* The live bytes of libtree-sitter (TINE_TS_MEMORY=1), else 0. */
uint64_t tsx_memory(int32_t unused) {
    (void) unused;
    return __atomic_load_n(&ts_live, __ATOMIC_RELAXED);
}

int32_t tsx_init(const uint8_t *path, size_t len) {
    if (ts_lib != NULL) {
        return 1;
    }
    char name[4096];
    if (len >= sizeof name) {
        return 0;
    }
    memcpy(name, path, len);
    name[len] = 0;
    void *lib = dlopen(name, RTLD_NOW | RTLD_GLOBAL);
    if (lib == NULL) {
        return 0;
    }
#define LOAD(field, symbol) \
    *(void **) &ts.field = dlsym(lib, symbol); \
    if (ts.field == NULL) { dlclose(lib); return 0; }
    LOAD(parser_new, "ts_parser_new")
    LOAD(parser_delete, "ts_parser_delete")
    LOAD(parser_set_language, "ts_parser_set_language")
    LOAD(parser_reset, "ts_parser_reset")
    LOAD(parser_parse_with_options, "ts_parser_parse_with_options")
    LOAD(tree_delete, "ts_tree_delete")
    LOAD(tree_edit, "ts_tree_edit")
    LOAD(tree_root_node, "ts_tree_root_node")
    LOAD(node_start_byte, "ts_node_start_byte")
    LOAD(node_end_byte, "ts_node_end_byte")
    LOAD(query_new, "ts_query_new")
    LOAD(query_delete, "ts_query_delete")
    LOAD(query_capture_count, "ts_query_capture_count")
    LOAD(query_pattern_count, "ts_query_pattern_count")
    LOAD(query_capture_name_for_id, "ts_query_capture_name_for_id")
    LOAD(query_string_value_for_id, "ts_query_string_value_for_id")
    LOAD(query_predicates_for_pattern, "ts_query_predicates_for_pattern")
    LOAD(query_cursor_new, "ts_query_cursor_new")
    LOAD(query_cursor_delete, "ts_query_cursor_delete")
    LOAD(query_cursor_exec, "ts_query_cursor_exec")
    LOAD(query_cursor_set_byte_range, "ts_query_cursor_set_byte_range")
    LOAD(query_cursor_next_capture, "ts_query_cursor_next_capture")
    LOAD(query_cursor_next_match, "ts_query_cursor_next_match")
    LOAD(query_cursor_set_match_limit, "ts_query_cursor_set_match_limit")
    LOAD(parser_set_included_ranges, "ts_parser_set_included_ranges")
    LOAD(node_start_point, "ts_node_start_point")
    LOAD(node_end_point, "ts_node_end_point")
    LOAD(node_parent, "ts_node_parent")
    LOAD(node_child, "ts_node_child")
    LOAD(node_child_count, "ts_node_child_count")
    LOAD(node_type, "ts_node_type")
    LOAD(node_symbol, "ts_node_symbol")
    LOAD(node_is_named, "ts_node_is_named")
    LOAD(node_is_missing, "ts_node_is_missing")
    LOAD(node_is_extra, "ts_node_is_extra")
    LOAD(node_is_error, "ts_node_is_error")
    LOAD(node_has_error, "ts_node_has_error")
    LOAD(node_is_null, "ts_node_is_null")
    LOAD(node_eq, "ts_node_eq")
    LOAD(node_descendant_for_byte_range, "ts_node_descendant_for_byte_range")
    LOAD(node_string, "ts_node_string")
    LOAD(language_symbol_name, "ts_language_symbol_name")
    LOAD(language_symbol_count, "ts_language_symbol_count")
    LOAD(tree_cursor_new, "ts_tree_cursor_new")
    LOAD(tree_cursor_delete, "ts_tree_cursor_delete")
    LOAD(tree_cursor_goto_first_child, "ts_tree_cursor_goto_first_child")
    LOAD(tree_cursor_goto_next_sibling, "ts_tree_cursor_goto_next_sibling")
    LOAD(tree_cursor_goto_parent, "ts_tree_cursor_goto_parent")
    LOAD(tree_cursor_current_node, "ts_tree_cursor_current_node")
    LOAD(tree_cursor_current_field_id, "ts_tree_cursor_current_field_id")
    LOAD(node_descendant_count, "ts_node_descendant_count")
    LOAD(language_symbol_type, "ts_language_symbol_type")
    LOAD(language_field_count, "ts_language_field_count")
    LOAD(language_field_name_for_id, "ts_language_field_name_for_id")
    LOAD(language_symbol_for_name, "ts_language_symbol_for_name")
#undef LOAD
    *(void **) &ts.language_subtypes = dlsym(lib, "ts_language_subtypes");
    const char *count = getenv("TINE_TS_MEMORY");
    if (count != NULL && strcmp(count, "1") == 0) {
        void (*set_allocator)(void *(*)(size_t), void *(*)(size_t, size_t), void *(*)(void *, size_t), void (*)(void *));
        *(void **) &set_allocator = dlsym(lib, "ts_set_allocator");
        if (set_allocator != NULL) {
            set_allocator(count_malloc, count_calloc, count_realloc, count_free);
        }
    }
    ts_lib = lib;
    return 1;
}

/* Loads a grammar: path of the shared object and name of its function (tree_sitter_rust...). */
uint64_t tsx_language(const uint8_t *path, size_t path_len, const uint8_t *symbol, size_t symbol_len) {
    char p[4096], s[256];
    if (ts_lib == NULL || path_len >= sizeof p || symbol_len >= sizeof s) {
        return 0;
    }
    memcpy(p, path, path_len);
    p[path_len] = 0;
    memcpy(s, symbol, symbol_len);
    s[symbol_len] = 0;
    void *lib = dlopen(p, RTLD_NOW | RTLD_LOCAL);
    if (lib == NULL) {
        return 0;
    }
    const TSLanguage *(*fn)(void);
    *(void **) &fn = dlsym(lib, s);
    if (fn == NULL) {
        return 0;
    }
    return (uint64_t) (uintptr_t) fn();
}

/* ---------------------------------------------------------------- documents and layers */

/*
 * A document is the text (gap buffer) and its layers: the root layer parses the whole text with the
 * grammar of the document; an injection layer parses only some ranges with another grammar (a code
 * block of markdown, the script of HTML...). Every layer reads the text of its document.
 */
typedef struct Doc Doc;

typedef struct {
    Doc *doc;
    const TSLanguage *language;
    TSParser *parser;
    TSTree *tree;
    /* A parse that ran out of time resumes only if the text did not change since. */
    bool in_progress;
    struct timespec deadline;
    /* Included ranges; none: the whole text. */
    TSRange *ranges;
    uint32_t range_count;
} Layer;

struct Doc {
    /*
     * Offset of the first byte of buf in the text of the editor: 0 for a whole text, the start of the
     * window for a big file (only the bytes of the window are copied, the root layer parses them alone
     * with included ranges, and every position stays the one of the whole text).
     */
    size_t base;
    char *buf;
    size_t cap;
    size_t gap_start;
    size_t gap_end;
    Layer **layers;
    uint32_t layer_count;
    char *scratch;
    size_t scratch_cap;
};

static size_t doc_len(const Doc *d) {
    return d->cap - (d->gap_end - d->gap_start);
}

static void doc_move_gap(Doc *d, size_t pos) {
    if (pos < d->gap_start) {
        size_t n = d->gap_start - pos;
        memmove(d->buf + d->gap_end - n, d->buf + pos, n);
        d->gap_start -= n;
        d->gap_end -= n;
    } else if (pos > d->gap_start) {
        size_t n = pos - d->gap_start;
        memmove(d->buf + d->gap_start, d->buf + d->gap_end, n);
        d->gap_start += n;
        d->gap_end += n;
    }
}

static bool doc_reserve(Doc *d, size_t extra) {
    size_t gap = d->gap_end - d->gap_start;
    if (gap >= extra) {
        return true;
    }
    size_t len = doc_len(d);
    size_t cap = d->cap * 2;
    if (cap < len + extra + 4096) {
        cap = len + extra + 4096;
    }
    char *nb = malloc(cap);
    if (nb == NULL) {
        return false;
    }
    size_t tail = d->cap - d->gap_end;
    memcpy(nb, d->buf, d->gap_start);
    memcpy(nb + cap - tail, d->buf + d->gap_end, tail);
    free(d->buf);
    d->buf = nb;
    d->gap_end = cap - tail;
    d->cap = cap;
    return true;
}

static Layer *layer_create(Doc *d, const TSLanguage *language) {
    Layer *l = calloc(1, sizeof(Layer));
    if (l == NULL) {
        return NULL;
    }
    l->doc = d;
    l->language = language;
    l->parser = ts.parser_new();
    if (l->parser == NULL || !ts.parser_set_language(l->parser, language)) {
        if (l->parser != NULL) {
            ts.parser_delete(l->parser);
        }
        free(l);
        return NULL;
    }
    Layer **more = realloc(d->layers, sizeof(Layer *) * (d->layer_count + 1));
    if (more == NULL) {
        ts.parser_delete(l->parser);
        free(l);
        return NULL;
    }
    d->layers = more;
    d->layers[d->layer_count++] = l;
    return l;
}

static void layer_destroy(Layer *l) {
    if (l->tree != NULL) {
        ts.tree_delete(l->tree);
    }
    ts.parser_delete(l->parser);
    free(l->ranges);
    free(l);
}

uint64_t tsx_doc_new(uint64_t language) {
    if (ts_lib == NULL || language == 0) {
        return 0;
    }
    Doc *d = calloc(1, sizeof(Doc));
    if (d == NULL) {
        return 0;
    }
    d->cap = 4096;
    d->buf = malloc(d->cap);
    d->gap_start = 0;
    d->gap_end = d->cap;
    if (d->buf == NULL || layer_create(d, (const TSLanguage *) (uintptr_t) language) == NULL) {
        free(d->buf);
        free(d->layers);
        free(d);
        return 0;
    }
    return (uint64_t) (uintptr_t) d;
}

int32_t tsx_doc_free(uint64_t handle) {
    Doc *d = (Doc *) (uintptr_t) handle;
    if (d == NULL) {
        return 0;
    }
    for (uint32_t i = 0; i < d->layer_count; i++) {
        layer_destroy(d->layers[i]);
    }
    free(d->layers);
    free(d->buf);
    free(d->scratch);
    free(d);
    return 0;
}

uint64_t tsx_doc_length(uint64_t handle) {
    return doc_len((Doc *) (uintptr_t) handle);
}

/*
 * Empties the copy of a document: it will hold the text that starts at base (a window of a big file).
 * The trees are deleted, the parsers start again.
 */
int32_t tsx_doc_reset(uint64_t handle, uint64_t base) {
    Doc *d = (Doc *) (uintptr_t) handle;
    d->gap_start = 0;
    d->gap_end = d->cap;
    d->base = (size_t) base;
    for (uint32_t i = 0; i < d->layer_count; i++) {
        Layer *l = d->layers[i];
        if (l->tree != NULL) {
            ts.tree_delete(l->tree);
            l->tree = NULL;
        }
        ts.parser_reset(l->parser);
        l->in_progress = false;
    }
    return 0;
}

/* The root layer of a document: the handle of the queries and nodes of the whole text. */
uint64_t tsx_doc_root(uint64_t handle) {
    Doc *d = (Doc *) (uintptr_t) handle;
    return d == NULL ? 0 : (uint64_t) (uintptr_t) d->layers[0];
}

/* A new injection layer of a document; 0 on failure. It parses nothing until it has ranges. */
uint64_t tsx_layer_new(uint64_t doc_handle, uint64_t language) {
    Doc *d = (Doc *) (uintptr_t) doc_handle;
    if (d == NULL || language == 0) {
        return 0;
    }
    Layer *l = layer_create(d, (const TSLanguage *) (uintptr_t) language);
    return (uint64_t) (uintptr_t) l;
}

int32_t tsx_layer_free(uint64_t handle) {
    Layer *l = (Layer *) (uintptr_t) handle;
    if (l == NULL) {
        return 0;
    }
    Doc *d = l->doc;
    for (uint32_t i = 1; i < d->layer_count; i++) {
        if (d->layers[i] == l) {
            memmove(d->layers + i, d->layers + i + 1, sizeof(Layer *) * (d->layer_count - i - 1));
            d->layer_count--;
            layer_destroy(l);
            return 1;
        }
    }
    return 0;
}

static TSPoint point(uint64_t packed) {
    TSPoint p = { (uint32_t) (packed >> 32), (uint32_t) (packed & 0xffffffffu) };
    return p;
}

/*
 * Sets the ranges of an injection layer: records of six uint32 (start byte, end byte, start row,
 * start column, end row, end column), sorted and disjoint. Returns 1 when they changed.
 */
int32_t tsx_layer_set_ranges(uint64_t handle, const uint8_t *records, size_t len) {
    Layer *l = (Layer *) (uintptr_t) handle;
    uint32_t n = (uint32_t) (len / 24);
    const uint32_t *r = (const uint32_t *) records;
    bool same = n == l->range_count;
    for (uint32_t i = 0; same && i < n; i++) {
        TSRange *o = &l->ranges[i];
        same = o->start_byte == r[i * 6] && o->end_byte == r[i * 6 + 1] && o->start_point.row == r[i * 6 + 2]
            && o->start_point.column == r[i * 6 + 3] && o->end_point.row == r[i * 6 + 4] && o->end_point.column == r[i * 6 + 5];
    }
    if (same) {
        return 0;
    }
    TSRange *ranges = calloc(n == 0 ? 1 : n, sizeof(TSRange));
    for (uint32_t i = 0; i < n; i++) {
        ranges[i].start_byte = r[i * 6];
        ranges[i].end_byte = r[i * 6 + 1];
        ranges[i].start_point.row = r[i * 6 + 2];
        ranges[i].start_point.column = r[i * 6 + 3];
        ranges[i].end_point.row = r[i * 6 + 4];
        ranges[i].end_point.column = r[i * 6 + 5];
    }
    free(l->ranges);
    l->ranges = ranges;
    l->range_count = n;
    if (l->in_progress) {
        ts.parser_reset(l->parser);
        l->in_progress = false;
    }
    ts.parser_set_included_ranges(l->parser, ranges, n);
    return 1;
}

/*
 * Replaces [start, end) by text. The points (row << 32 | column) are those of start, of end before the
 * edit and of the end of the new text: tree-sitter needs them right to reuse the old trees.
 * Positions are those of the whole text. With a window: an edit before it moves it, an edit after it
 * changes nothing, an edit across one of its ends returns 3 (the window must be copied again).
 * Returns 0 on success.
 */
int32_t tsx_doc_replace(uint64_t handle, uint64_t start, uint64_t end, uint64_t start_point, uint64_t old_end_point,
                        uint64_t new_end_point, const uint8_t *text, size_t len) {
    Doc *d = (Doc *) (uintptr_t) handle;
    size_t total = doc_len(d);
    if (start > end) {
        return 1;
    }
    if (start > d->base + total) {
        return 0;
    }
    if (end < d->base || (end == d->base && start < d->base)) {
        d->base = d->base + len - (size_t) (end - start);
    } else if (start < d->base || end > d->base + total) {
        return 3;
    } else {
        if (!doc_reserve(d, len)) {
            return 2;
        }
        doc_move_gap(d, end - d->base);
        d->gap_start = start - d->base;
        memcpy(d->buf + d->gap_start, text, len);
        d->gap_start += len;
    }
    TSInputEdit e;
    e.start_byte = (uint32_t) start;
    e.old_end_byte = (uint32_t) end;
    e.new_end_byte = (uint32_t) (start + len);
    e.start_point = point(start_point);
    e.old_end_point = point(old_end_point);
    e.new_end_point = point(new_end_point);
    for (uint32_t i = 0; i < d->layer_count; i++) {
        Layer *l = d->layers[i];
        if (l->tree != NULL) {
            ts.tree_edit(l->tree, &e);
        }
        if (l->in_progress) {
            ts.parser_reset(l->parser);
            l->in_progress = false;
        }
        /* Ranges after the edit move with the text (Tenor sets them again after the next parse). */
        for (uint32_t k = 0; k < l->range_count; k++) {
            TSRange *r = &l->ranges[k];
            if (r->start_byte >= end) {
                r->start_byte = (uint32_t) (r->start_byte - end + start + len);
            }
            if (r->end_byte == UINT32_MAX) {
                /* A window: its range ends with the text it holds (the read gives nothing past it). */
            } else if (r->end_byte >= end) {
                r->end_byte = (uint32_t) (r->end_byte - end + start + len);
            } else if (r->end_byte > start) {
                r->end_byte = (uint32_t) (start + len);
            }
        }
    }
    return 0;
}

static const char *doc_read(void *payload, uint32_t byte, TSPoint position, uint32_t *bytes_read) {
    /* Only bytes matter: the parser computes the points itself while reading. */
    (void) position;
    Doc *d = ((Layer *) payload)->doc;
    size_t len = doc_len(d);
    if (byte < d->base || byte - d->base >= len) {
        *bytes_read = 0;
        return "";
    }
    byte -= (uint32_t) d->base;
    if (byte < d->gap_start) {
        *bytes_read = (uint32_t) (d->gap_start - byte);
        return d->buf + byte;
    }
    size_t off = d->gap_end + (byte - d->gap_start);
    *bytes_read = (uint32_t) (d->cap - off);
    return d->buf + off;
}

/*
 * The text of a document for the Tenor port of tree-sitter (tsp_set_doc in tsport.c): the chunk that
 * holds byte (a position of the whole text), or length 0 past the end.
 */
const char *tsx_doc_chunk(void *payload, uint32_t byte, uint32_t *length) {
    Doc *d = payload;
    size_t len = doc_len(d);
    if (byte < d->base || byte - d->base >= len) {
        *length = 0;
        return "";
    }
    byte -= (uint32_t) d->base;
    if (byte < d->gap_start) {
        *length = (uint32_t) (d->gap_start - byte);
        return d->buf + byte;
    }
    size_t off = d->gap_end + (byte - d->gap_start);
    *length = (uint32_t) (d->cap - off);
    return d->buf + off;
}

static bool past_deadline(TSParseState *state) {
    Layer *l = state->payload;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec > l->deadline.tv_sec || (now.tv_sec == l->deadline.tv_sec && now.tv_nsec >= l->deadline.tv_nsec);
}

/* Parses a layer for at most budget_us microseconds (0: no limit). 1: tree up to date, 0: to be continued. */
int32_t tsx_layer_parse(uint64_t handle, uint64_t budget_us) {
    Layer *l = (Layer *) (uintptr_t) handle;
    TSInput input = { l, doc_read, 0, NULL };
    TSParseOptions options = { l, NULL };
    if (budget_us > 0) {
        /*
         * tree-sitter checks the callback only every hundred operations, and an operation that reuses
         * old subtrees can be long: the deadline is set early so that the slice ends within the budget.
         */
        budget_us = budget_us * 3 / 5;
        if (budget_us == 0) {
            budget_us = 1;
        }
        clock_gettime(CLOCK_MONOTONIC, &l->deadline);
        l->deadline.tv_sec += (time_t) (budget_us / 1000000);
        l->deadline.tv_nsec += (long) (budget_us % 1000000) * 1000;
        if (l->deadline.tv_nsec >= 1000000000) {
            l->deadline.tv_sec += 1;
            l->deadline.tv_nsec -= 1000000000;
        }
        options.progress_callback = past_deadline;
    }
    TSTree *tree = ts.parser_parse_with_options(l->parser, l->tree, input, options);
    if (tree == NULL) {
        l->in_progress = true;
        return 0;
    }
    l->in_progress = false;
    if (l->tree != NULL) {
        ts.tree_delete(l->tree);
    }
    l->tree = tree;
    return 1;
}

static void *drop_worker(void *arg) {
    ts.tree_delete((TSTree *) arg);
#ifdef __GLIBC__
    /* A freed tree is millions of small blocks: give the free memory of the heap back to the system. */
    malloc_trim(0);
#endif
    return NULL;
}

/*
 * Frees the tree of a layer (kept elsewhere as a compact copy): the next parse starts from nothing.
 * A big tree is freed by a thread (135 ms for 3.8 M nodes): nothing else holds it. Returns 1 when
 * there was one.
 */
int32_t tsx_layer_drop_tree(uint64_t handle) {
    Layer *l = (Layer *) (uintptr_t) handle;
    if (l == NULL || l->tree == NULL) {
        return 0;
    }
    TSTree *tree = l->tree;
    l->tree = NULL;
    ts.parser_reset(l->parser);
    l->in_progress = false;
    pthread_t thread;
    pthread_attr_t attr;
    bool started = false;
    if (pthread_attr_init(&attr) == 0) {
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        started = pthread_create(&thread, &attr, drop_worker, tree) == 0;
        pthread_attr_destroy(&attr);
    }
    if (!started) {
        drop_worker(tree);
    }
    return 1;
}

/* Gives back to the system the free memory of the heap. */
int32_t tsx_trim(void) {
#ifdef __GLIBC__
    return malloc_trim(0);
#else
    return 0;
#endif
}

int32_t tsx_layer_has_tree(uint64_t handle) {
    Layer *l = (Layer *) (uintptr_t) handle;
    return l != NULL && l->tree != NULL;
}

/* The root layer, for the former API. */
int32_t tsx_doc_parse(uint64_t handle, uint64_t budget_us) {
    return tsx_layer_parse(tsx_doc_root(handle), budget_us);
}

int32_t tsx_doc_has_tree(uint64_t handle) {
    return tsx_layer_has_tree(tsx_doc_root(handle));
}

/* Copies [start, end) of the document into the scratch buffer. */
static const char *doc_text(Doc *d, size_t start, size_t end) {
    size_t n = end - start;
    if (d->scratch_cap < n + 1) {
        free(d->scratch);
        d->scratch_cap = n + 64;
        d->scratch = malloc(d->scratch_cap);
    }
    size_t len = doc_len(d);
    for (size_t i = 0; i < n; i++) {
        size_t p = start + i;
        if (p < d->base || p - d->base >= len) {
            d->scratch[i] = ' ';
            continue;
        }
        p -= d->base;
        d->scratch[i] = p < d->gap_start ? d->buf[p] : d->buf[d->gap_end + (p - d->gap_start)];
    }
    d->scratch[n] = 0;
    return d->scratch;
}

/* ---------------------------------------------------------------- queries */

enum { P_EQ = 1, P_MATCH = 2, P_ANY_OF = 3, P_KIND_EQ = 4, P_SAME_LINE = 5, P_ONE_LINE = 6 };

typedef struct {
    int kind;
    bool negate;
    uint32_t capture;
    /* Second operand: a capture (other >= 0) or strings. */
    int64_t other;
    char **values;
    uint32_t value_count;
    regex_t regex;
    bool regex_ok;
} Predicate;

typedef struct {
    TSQuery *query;
    Predicate **predicates;
    uint32_t *predicate_counts;
    uint32_t pattern_count;
} Query;

static uint32_t last_error_offset = 0;
static int last_error_type = 0;

/* Rewrites the escapes of Rust regexes that POSIX extended expressions lack. */
static char *posix_regex(const char *src) {
    size_t n = strlen(src);
    char *out = malloc(n * 12 + 1);
    size_t o = 0;
    bool in_class = false;
    for (size_t i = 0; i < n; i++) {
        if (in_class && src[i] == '\\' && i + 1 < n) {
            /* Inside [...] a class is written without its brackets: [A-Z\d_] is [A-Z0-9_]. */
            const char *rep = NULL;
            switch (src[i + 1]) {
                case 'd': rep = "0-9"; break;
                case 'w': rep = "A-Za-z0-9_"; break;
                case 's': rep = "[:space:]"; break;
                default: break;
            }
            if (rep != NULL) {
                size_t l = strlen(rep);
                memcpy(out + o, rep, l);
                o += l;
            } else {
                out[o++] = src[i + 1];
            }
            i++;
            continue;
        }
        if (src[i] == '[' && !in_class) {
            in_class = true;
            out[o++] = src[i];
            /* A ] just after [ or [^ belongs to the class. */
            if (i + 1 < n && src[i + 1] == '^') {
                out[o++] = src[++i];
            }
            if (i + 1 < n && src[i + 1] == ']') {
                out[o++] = src[++i];
            }
            continue;
        }
        if (src[i] == ']' && in_class) {
            in_class = false;
            out[o++] = src[i];
            continue;
        }
        /* (?:x) is (x) for a match without captures; (?i) is REG_ICASE (see posix_flags). */
        if (src[i] == '(' && i + 2 < n && src[i + 1] == '?' && src[i + 2] == ':') {
            out[o++] = '(';
            i += 2;
            continue;
        }
        if (src[i] == '(' && i + 3 < n && src[i + 1] == '?' && src[i + 2] == 'i' && src[i + 3] == ')') {
            i += 3;
            continue;
        }
        if (src[i] == '\\' && i + 1 < n) {
            const char *rep = NULL;
            switch (src[i + 1]) {
                case 'd': rep = "[0-9]"; break;
                case 'D': rep = "[^0-9]"; break;
                case 'w': rep = "[A-Za-z0-9_]"; break;
                case 'W': rep = "[^A-Za-z0-9_]"; break;
                case 's': rep = "[[:space:]]"; break;
                case 'S': rep = "[^[:space:]]"; break;
                default: break;
            }
            if (rep != NULL) {
                size_t l = strlen(rep);
                memcpy(out + o, rep, l);
                o += l;
                i++;
                continue;
            }
            out[o++] = src[i];
            out[o++] = src[i + 1];
            i++;
            continue;
        }
        out[o++] = src[i];
    }
    out[o] = 0;
    return out;
}

uint64_t tsx_query_new(uint64_t language, const uint8_t *source, size_t len) {
    if (ts_lib == NULL || language == 0) {
        return 0;
    }
    uint32_t offset = 0;
    int type = 0;
    TSQuery *q = ts.query_new((const TSLanguage *) (uintptr_t) language, (const char *) source, (uint32_t) len, &offset, &type);
    if (q == NULL) {
        last_error_offset = offset;
        last_error_type = type;
        return 0;
    }
    Query *query = calloc(1, sizeof(Query));
    query->query = q;
    query->pattern_count = ts.query_pattern_count(q);
    query->predicates = calloc(query->pattern_count, sizeof(Predicate *));
    query->predicate_counts = calloc(query->pattern_count, sizeof(uint32_t));
    for (uint32_t p = 0; p < query->pattern_count; p++) {
        uint32_t steps = 0;
        const TSQueryPredicateStep *s = ts.query_predicates_for_pattern(q, p, &steps);
        uint32_t i = 0;
        while (i < steps) {
            uint32_t j = i;
            while (j < steps && s[j].type != 0) {
                j++;
            }
            /* s[i..j): name, arguments. */
            if (j > i && s[i].type == 2) {
                uint32_t l;
                const char *name = ts.query_string_value_for_id(q, s[i].value_id, &l);
                int kind = 0;
                bool negate = strncmp(name, "not-", 4) == 0;
                const char *base = negate ? name + 4 : name;
                if (strcmp(base, "eq?") == 0) {
                    kind = P_EQ;
                } else if (strcmp(base, "match?") == 0 || strcmp(base, "lua-match?") == 0) {
                    kind = P_MATCH;
                } else if (strcmp(base, "any-of?") == 0) {
                    kind = P_ANY_OF;
                } else if (strcmp(base, "kind-eq?") == 0) {
                    kind = P_KIND_EQ;
                } else if (strcmp(base, "same-line?") == 0) {
                    kind = P_SAME_LINE;
                } else if (strcmp(base, "one-line?") == 0) {
                    kind = P_ONE_LINE;
                }
                if (kind == P_ONE_LINE && j - i >= 2 && s[i + 1].type == 1) {
                    Predicate *pr;
                    query->predicates[p] = realloc(query->predicates[p], sizeof(Predicate) * (query->predicate_counts[p] + 1));
                    pr = &query->predicates[p][query->predicate_counts[p]++];
                    memset(pr, 0, sizeof *pr);
                    pr->kind = kind;
                    pr->negate = negate;
                    pr->capture = s[i + 1].value_id;
                    pr->other = -1;
                } else if (kind == P_SAME_LINE && j - i >= 3 && s[i + 1].type == 1 && s[i + 2].type == 1) {
                    Predicate *pr;
                    query->predicates[p] = realloc(query->predicates[p], sizeof(Predicate) * (query->predicate_counts[p] + 1));
                    pr = &query->predicates[p][query->predicate_counts[p]++];
                    memset(pr, 0, sizeof *pr);
                    pr->kind = kind;
                    pr->negate = negate;
                    pr->capture = s[i + 1].value_id;
                    pr->other = s[i + 2].value_id;
                } else if (kind != 0 && kind != P_ONE_LINE && kind != P_SAME_LINE && j - i >= 3 && s[i + 1].type == 1) {
                    Predicate *pr;
                    query->predicates[p] = realloc(query->predicates[p], sizeof(Predicate) * (query->predicate_counts[p] + 1));
                    pr = &query->predicates[p][query->predicate_counts[p]++];
                    memset(pr, 0, sizeof *pr);
                    pr->kind = kind;
                    pr->negate = negate;
                    pr->capture = s[i + 1].value_id;
                    pr->other = -1;
                    if (kind == P_EQ && s[i + 2].type == 1) {
                        pr->other = s[i + 2].value_id;
                    } else {
                        pr->value_count = j - i - 2;
                        pr->values = calloc(pr->value_count, sizeof(char *));
                        for (uint32_t k = 0; k < pr->value_count; k++) {
                            const char *v = ts.query_string_value_for_id(q, s[i + 2 + k].value_id, &l);
                            pr->values[k] = strndup(v, l);
                        }
                        if (kind == P_MATCH) {
                            char *rx = posix_regex(pr->values[0]);
                            int flags = REG_EXTENDED | REG_NOSUB | (strstr(pr->values[0], "(?i)") != NULL ? REG_ICASE : 0);
                            pr->regex_ok = regcomp(&pr->regex, rx, flags) == 0;
                            free(rx);
                        }
                    }
                }
            }
            i = j + 1;
        }
    }
    return (uint64_t) (uintptr_t) query;
}

uint32_t tsx_query_error_offset(uint32_t unused) {
    (void) unused;
    return last_error_offset;
}

int32_t tsx_query_error_type(uint32_t unused) {
    (void) unused;
    return last_error_type;
}

int32_t tsx_query_free(uint64_t handle) {
    Query *q = (Query *) (uintptr_t) handle;
    if (q == NULL) {
        return 0;
    }
    for (uint32_t p = 0; p < q->pattern_count; p++) {
        for (uint32_t i = 0; i < q->predicate_counts[p]; i++) {
            Predicate *pr = &q->predicates[p][i];
            for (uint32_t k = 0; k < pr->value_count; k++) {
                free(pr->values[k]);
            }
            free(pr->values);
            if (pr->regex_ok) {
                regfree(&pr->regex);
            }
        }
        free(q->predicates[p]);
    }
    free(q->predicates);
    free(q->predicate_counts);
    ts.query_delete(q->query);
    free(q);
    return 0;
}

uint32_t tsx_query_capture_count(uint64_t handle) {
    return ts.query_capture_count(((Query *) (uintptr_t) handle)->query);
}

/* Writes the name of a capture into out; returns its length (may exceed the size of out). */
uint64_t tsx_query_capture_name(uint64_t handle, uint32_t index, uint8_t *out, size_t cap) {
    uint32_t len = 0;
    const char *name = ts.query_capture_name_for_id(((Query *) (uintptr_t) handle)->query, index, &len);
    memcpy(out, name, len < cap ? len : cap);
    return len;
}

static bool capture_node(const TSQueryMatch *m, uint32_t capture, TSNode *out) {
    for (uint16_t i = 0; i < m->capture_count; i++) {
        if (m->captures[i].index == capture) {
            *out = m->captures[i].node;
            return true;
        }
    }
    return false;
}

static bool predicates_hold(Doc *d, Query *q, const TSQueryMatch *m) {
    uint32_t count = q->predicate_counts[m->pattern_index];
    for (uint32_t i = 0; i < count; i++) {
        Predicate *pr = &q->predicates[m->pattern_index][i];
        TSNode node;
        if (!capture_node(m, pr->capture, &node)) {
            continue;
        }
        uint32_t s = ts.node_start_byte(node), e = ts.node_end_byte(node);
        bool ok = true;
        if (pr->kind == P_EQ && pr->other >= 0) {
            TSNode other;
            if (capture_node(m, (uint32_t) pr->other, &other)) {
                char *a = strdup(doc_text(d, s, e));
                ok = strcmp(a, doc_text(d, ts.node_start_byte(other), ts.node_end_byte(other))) == 0;
                free(a);
            }
        } else if (pr->kind == P_EQ || pr->kind == P_ANY_OF) {
            const char *text = doc_text(d, s, e);
            ok = false;
            for (uint32_t k = 0; k < pr->value_count; k++) {
                if (strcmp(text, pr->values[k]) == 0) {
                    ok = true;
                    break;
                }
            }
        } else if (pr->kind == P_MATCH) {
            ok = pr->regex_ok && regexec(&pr->regex, doc_text(d, s, e), 0, NULL, 0) == 0;
        } else if (pr->kind == P_KIND_EQ) {
            const char *type = ts.node_type(node);
            ok = false;
            for (uint32_t k = 0; k < pr->value_count; k++) {
                if (strcmp(type, pr->values[k]) == 0) {
                    ok = true;
                    break;
                }
            }
        } else if (pr->kind == P_SAME_LINE) {
            TSNode other;
            if (capture_node(m, (uint32_t) pr->other, &other)) {
                ok = ts.node_start_point(node).row == ts.node_start_point(other).row;
            }
        } else if (pr->kind == P_ONE_LINE) {
            ok = ts.node_start_point(node).row == ts.node_end_point(node).row;
        }
        if (ok == pr->negate) {
            return false;
        }
    }
    return true;
}

/*
 * Runs a query on [start, end) of a layer. Writes records of four uint32: start, end, capture, pattern.
 * Returns the number of records written, at most cap / 16.
 */
uint64_t tsx_captures(uint64_t layer_handle, uint64_t query_handle, uint64_t start, uint64_t end, uint8_t *out, size_t cap) {
    Layer *l = (Layer *) (uintptr_t) layer_handle;
    Query *q = (Query *) (uintptr_t) query_handle;
    if (l == NULL || q == NULL || l->tree == NULL) {
        return 0;
    }
    Doc *d = l->doc;
    TSQueryCursor *cursor = ts.query_cursor_new();
    ts.query_cursor_set_match_limit(cursor, 256);
    ts.query_cursor_set_byte_range(cursor, (uint32_t) start, (uint32_t) end);
    ts.query_cursor_exec(cursor, q->query, ts.tree_root_node(l->tree));
    TSQueryMatch match;
    uint32_t index;
    uint64_t n = 0;
    uint64_t max = cap / 16;
    uint32_t *records = (uint32_t *) out;
    while (n < max && ts.query_cursor_next_capture(cursor, &match, &index)) {
        if (!predicates_hold(d, q, &match)) {
            continue;
        }
        TSNode node = match.captures[index].node;
        records[n * 4] = ts.node_start_byte(node);
        records[n * 4 + 1] = ts.node_end_byte(node);
        records[n * 4 + 2] = match.captures[index].index;
        records[n * 4 + 3] = match.pattern_index;
        n++;
    }
    ts.query_cursor_delete(cursor);
    return n;
}

/*
 * Runs a query on [start, end) of a layer, match by match. Writes records of eleven uint32: match
 * number, pattern, capture, start, end, symbol, child count, start row, start column, end row, end column (one per captured node: a quantified capture gives
 * several). Returns the number of records written, at most cap / 44.
 */
uint64_t tsx_matches(uint64_t layer_handle, uint64_t query_handle, uint64_t start, uint64_t end, uint8_t *out, size_t cap) {
    Layer *l = (Layer *) (uintptr_t) layer_handle;
    Query *q = (Query *) (uintptr_t) query_handle;
    if (l == NULL || q == NULL || l->tree == NULL) {
        return 0;
    }
    TSQueryCursor *cursor = ts.query_cursor_new();
    ts.query_cursor_set_match_limit(cursor, 256);
    ts.query_cursor_set_byte_range(cursor, (uint32_t) start, (uint32_t) end);
    ts.query_cursor_exec(cursor, q->query, ts.tree_root_node(l->tree));
    TSQueryMatch match;
    uint64_t n = 0;
    uint64_t max = cap / 44;
    uint32_t number = 0;
    uint32_t *records = (uint32_t *) out;
    while (ts.query_cursor_next_match(cursor, &match)) {
        if (!predicates_hold(l->doc, q, &match)) {
            continue;
        }
        if (n + match.capture_count > max) {
            break;
        }
        for (uint16_t i = 0; i < match.capture_count; i++) {
            TSNode node = match.captures[i].node;
            records[n * 11] = number;
            records[n * 11 + 1] = match.pattern_index;
            records[n * 11 + 2] = match.captures[i].index;
            records[n * 11 + 3] = ts.node_start_byte(node);
            records[n * 11 + 4] = ts.node_end_byte(node);
            records[n * 11 + 5] = ts.node_symbol(node);
            records[n * 11 + 6] = ts.node_child_count(node);
            TSPoint sp = ts.node_start_point(node);
            TSPoint ep = ts.node_end_point(node);
            records[n * 11 + 7] = sp.row;
            records[n * 11 + 8] = sp.column;
            records[n * 11 + 9] = ep.row;
            records[n * 11 + 10] = ep.column;
            n++;
        }
        number++;
    }
    ts.query_cursor_delete(cursor);
    return n;
}

uint32_t tsx_query_pattern_count(uint64_t handle) {
    return ((Query *) (uintptr_t) handle)->pattern_count;
}

/*
 * The predicates and directives of a pattern as text: one per line, the words separated by tabs,
 * a capture written "@name" ("set!\tinjection.language\trust", "is-not?\tlocal"). Returns the length
 * (may exceed cap).
 */
uint64_t tsx_query_pattern_text(uint64_t handle, uint32_t pattern, uint8_t *out, size_t cap) {
    Query *query = (Query *) (uintptr_t) handle;
    uint32_t steps = 0;
    const TSQueryPredicateStep *s = ts.query_predicates_for_pattern(query->query, pattern, &steps);
    size_t n = 0;
    bool first = true;
    for (uint32_t i = 0; i < steps; i++) {
        const char *word;
        uint32_t len = 0;
        if (s[i].type == 0) {
            if (n < cap) {
                out[n] = '\n';
            }
            n++;
            first = true;
            continue;
        }
        if (!first) {
            if (n < cap) {
                out[n] = '\t';
            }
            n++;
        }
        first = false;
        if (s[i].type == 1) {
            word = ts.query_capture_name_for_id(query->query, s[i].value_id, &len);
            if (n < cap) {
                out[n] = '@';
            }
            n++;
        } else {
            word = ts.query_string_value_for_id(query->query, s[i].value_id, &len);
        }
        for (uint32_t k = 0; k < len; k++) {
            if (n < cap) {
                /* Tabs and newlines inside strings would break the format. */
                char c = word[k];
                out[n] = (uint8_t) (c == '\t' || c == '\n' ? ' ' : c);
            }
            n++;
        }
    }
    return n;
}

/* ---------------------------------------------------------------- nodes */

enum { N_NAMED = 1, N_ERROR = 2, N_MISSING = 4, N_EXTRA = 8, N_HAS_ERROR = 16 };

static void node_record(TSNode node, uint32_t *r) {
    r[0] = ts.node_start_byte(node);
    r[1] = ts.node_end_byte(node);
    r[2] = ts.node_symbol(node);
    uint32_t flags = 0;
    if (ts.node_is_named(node)) {
        flags |= N_NAMED;
    }
    if (ts.node_is_error(node)) {
        flags |= N_ERROR;
    }
    if (ts.node_is_missing(node)) {
        flags |= N_MISSING;
    }
    if (ts.node_is_extra(node)) {
        flags |= N_EXTRA;
    }
    if (ts.node_has_error(node)) {
        flags |= N_HAS_ERROR;
    }
    r[3] = flags;
    r[4] = ts.node_child_count(node);
    r[5] = ts.node_start_point(node).row;
    r[6] = ts.node_end_point(node).row;
}

/*
 * The nodes that contain [start, end), from the root down to the smallest one: records of seven
 * uint32 (start, end, symbol, flags, child count, start row, end row). Returns the number of nodes
 * (at most cap / 28 are written: the deepest are cut).
 */
uint64_t tsx_node_path(uint64_t layer_handle, uint64_t start, uint64_t end, uint8_t *out, size_t cap) {
    Layer *l = (Layer *) (uintptr_t) layer_handle;
    if (l == NULL || l->tree == NULL) {
        return 0;
    }
    TSNode root = ts.tree_root_node(l->tree);
    TSNode node = ts.node_descendant_for_byte_range(root, (uint32_t) start, (uint32_t) end);
    if (ts.node_is_null(node)) {
        return 0;
    }
    /* Count the depth, then write from the root. */
    uint64_t depth = 0;
    for (TSNode n = node; !ts.node_is_null(n); n = ts.node_parent(n)) {
        depth++;
    }
    uint64_t max = cap / 28;
    uint32_t *records = (uint32_t *) out;
    uint64_t i = depth;
    for (TSNode n = node; !ts.node_is_null(n); n = ts.node_parent(n)) {
        i--;
        if (i < max) {
            node_record(n, records + i * 7);
        }
    }
    return depth < max ? depth : max;
}

/* The node of the path of [start, end) at a depth (0: root), or a null node. */
static bool node_at_depth(Layer *l, uint64_t start, uint64_t end, uint64_t depth, TSNode *out) {
    TSNode root = ts.tree_root_node(l->tree);
    TSNode node = ts.node_descendant_for_byte_range(root, (uint32_t) start, (uint32_t) end);
    if (ts.node_is_null(node)) {
        return false;
    }
    uint64_t total = 0;
    for (TSNode n = node; !ts.node_is_null(n); n = ts.node_parent(n)) {
        total++;
    }
    if (depth >= total) {
        return false;
    }
    TSNode n = node;
    for (uint64_t k = total - 1; k > depth; k--) {
        n = ts.node_parent(n);
    }
    *out = n;
    return true;
}

/*
 * The children of a node, given as its place in the path of [start, end) (see tsx_node_path):
 * records of seven uint32 as tsx_node_path. Returns the number of children (at most cap / 28 written).
 */
uint64_t tsx_node_children(uint64_t layer_handle, uint64_t start, uint64_t end, uint64_t depth, uint8_t *out, size_t cap) {
    Layer *l = (Layer *) (uintptr_t) layer_handle;
    TSNode node;
    if (l == NULL || l->tree == NULL || !node_at_depth(l, start, end, depth, &node)) {
        return 0;
    }
    uint32_t count = ts.node_child_count(node);
    uint64_t max = cap / 28;
    uint32_t *records = (uint32_t *) out;
    for (uint32_t i = 0; i < count && i < max; i++) {
        node_record(ts.node_child(node, i), records + i * 7);
    }
    return count < max ? count : max;
}

/* The S-expression of a node (see tsx_node_children for its address). Returns the length. */
uint64_t tsx_node_sexp(uint64_t layer_handle, uint64_t start, uint64_t end, uint64_t depth, uint8_t *out, size_t cap) {
    Layer *l = (Layer *) (uintptr_t) layer_handle;
    TSNode node;
    if (l == NULL || l->tree == NULL || !node_at_depth(l, start, end, depth, &node)) {
        return 0;
    }
    char *text = ts.node_string(node);
    size_t len = strlen(text);
    memcpy(out, text, len < cap ? len : cap);
    free(text);
    return len;
}

/* The name of a node type of a grammar ("function_item", "{"). Returns the length. */
uint64_t tsx_symbol_name(uint64_t language, uint32_t symbol, uint8_t *out, size_t cap) {
    const char *name = ts.language_symbol_name((const TSLanguage *) (uintptr_t) language, (uint16_t) symbol);
    if (name == NULL) {
        return 0;
    }
    size_t len = strlen(name);
    memcpy(out, name, len < cap ? len : cap);
    return len;
}

uint32_t tsx_symbol_count(uint64_t language) {
    return ts.language_symbol_count((const TSLanguage *) (uintptr_t) language);
}


/* ------------------------------------------------------------------ rainbow brackets */

static int is_bracket(const char *t) {
    return t != NULL && t[0] != 0 && t[1] == 0
        && (t[0] == '(' || t[0] == ')' || t[0] == '[' || t[0] == ']' || t[0] == '{' || t[0] == '}');
}

static int is_open_bracket(const char *t) {
    return t != NULL && t[0] != 0 && t[1] == 0 && (t[0] == '(' || t[0] == '[' || t[0] == '{');
}

static void brackets_walk(TSNode node, uint32_t depth, uint32_t start, uint32_t end, uint32_t *records, uint64_t max,
        uint64_t *n, int level) {
    if (level > 512) {
        return;
    }
    uint32_t count = ts.node_child_count(node);
    int scope = 0;
    for (uint32_t i = 0; i < count; i++) {
        TSNode c = ts.node_child(node, i);
        if (!ts.node_is_named(c) && is_open_bracket(ts.node_type(c))) {
            scope = 1;
            break;
        }
    }
    for (uint32_t i = 0; i < count && *n < max; i++) {
        TSNode c = ts.node_child(node, i);
        uint32_t cs = ts.node_start_byte(c);
        uint32_t ce = ts.node_end_byte(c);
        if (ce <= start || cs >= end) {
            continue;
        }
        if (!ts.node_is_named(c) && ts.node_child_count(c) == 0 && is_bracket(ts.node_type(c))) {
            if (!ts.node_is_missing(c) && ce == cs + 1) {
                records[*n * 2] = cs;
                records[*n * 2 + 1] = depth;
                (*n)++;
            }
        } else if (ts.node_child_count(c) > 0) {
            brackets_walk(c, depth + (uint32_t) scope, start, end, records, max, n, level + 1);
        }
    }
}

/*
 * The brackets ( ) [ ] { } of [start, end) with their depth: the number of nodes around them that
 * have an opening bracket as a direct child. Writes records of two uint32: byte, depth. Returns the
 * number of records, at most cap / 8.
 */
uint64_t tsx_brackets(uint64_t layer_handle, uint64_t start, uint64_t end, uint8_t *out, size_t cap) {
    Layer *l = (Layer *) (uintptr_t) layer_handle;
    if (l == NULL || l->tree == NULL) {
        return 0;
    }
    uint64_t n = 0;
    brackets_walk(ts.tree_root_node(l->tree), 0, (uint32_t) start, (uint32_t) end, (uint32_t *) out, cap / 8, &n, 0);
    return n;
}


/* ------------------------------------------------------------------ export to a compact tree */

/*
 * The visible nodes of a tree in pre-order, read by slices (tine.syntax.CompactTree builds its
 * arrays from them, then the tree of tree-sitter can be freed).
 */
typedef struct {
    TSTreeCursor cursor;
    uint32_t depth;
    bool started;
    bool done;
} Export;

/* Starts reading the nodes of a layer; 0 when it has no tree. */
uint64_t tsx_export_begin(uint64_t layer_handle) {
    Layer *l = (Layer *) (uintptr_t) layer_handle;
    if (l == NULL || l->tree == NULL) {
        return 0;
    }
    Export *e = calloc(1, sizeof(Export));
    if (e == NULL) {
        return 0;
    }
    e->cursor = ts.tree_cursor_new(ts.tree_root_node(l->tree));
    return (uint64_t) (uintptr_t) e;
}

/* The number of visible nodes of a layer (the root included). */
uint64_t tsx_export_count(uint64_t layer_handle) {
    Layer *l = (Layer *) (uintptr_t) layer_handle;
    if (l == NULL || l->tree == NULL) {
        return 0;
    }
    return ts.node_descendant_count(ts.tree_root_node(l->tree));
}

/*
 * The next nodes: records of five uint32 (start, end, symbol | flags << 16, field, depth). Returns
 * the number of records, at most cap / 20; 0 at the end.
 */
uint64_t tsx_export_next(uint64_t handle, uint8_t *out, size_t cap) {
    Export *e = (Export *) (uintptr_t) handle;
    uint64_t max = cap / 20;
    uint64_t n = 0;
    uint32_t *r = (uint32_t *) out;
    while (e != NULL && !e->done && n < max) {
        if (!e->started) {
            e->started = true;
        } else if (ts.tree_cursor_goto_first_child(&e->cursor)) {
            e->depth++;
        } else {
            for (;;) {
                if (ts.tree_cursor_goto_next_sibling(&e->cursor)) {
                    break;
                }
                if (!ts.tree_cursor_goto_parent(&e->cursor)) {
                    e->done = true;
                    return n;
                }
                e->depth--;
            }
        }
        TSNode node = ts.tree_cursor_current_node(&e->cursor);
        uint32_t flags = 0;
        if (ts.node_is_named(node)) {
            flags |= N_NAMED;
        }
        if (ts.node_is_error(node)) {
            flags |= N_ERROR;
        }
        if (ts.node_is_missing(node)) {
            flags |= N_MISSING;
        }
        if (ts.node_is_extra(node)) {
            flags |= N_EXTRA;
        }
        if (ts.node_has_error(node)) {
            flags |= N_HAS_ERROR;
        }
        r[n * 5] = ts.node_start_byte(node);
        r[n * 5 + 1] = ts.node_end_byte(node);
        r[n * 5 + 2] = (uint32_t) ts.node_symbol(node) | (flags << 16);
        r[n * 5 + 3] = ts.tree_cursor_current_field_id(&e->cursor);
        r[n * 5 + 4] = e->depth;
        n++;
    }
    return n;
}

int32_t tsx_export_end(uint64_t handle) {
    Export *e = (Export *) (uintptr_t) handle;
    if (e != NULL) {
        ts.tree_cursor_delete(&e->cursor);
        free(e);
    }
    return 0;
}

/* ------------------------------------------------------------------ grammar tables */

/* 0 regular (named), 1 anonymous, 2 supertype, 3 auxiliary (hidden). */
int32_t tsx_symbol_type(uint64_t language, uint32_t symbol) {
    return ts.language_symbol_type((const TSLanguage *) (uintptr_t) language, (uint16_t) symbol);
}

uint32_t tsx_field_count(uint64_t language) {
    return ts.language_field_count((const TSLanguage *) (uintptr_t) language);
}

/* The name of a field (ids from 1). Returns the length. */
uint64_t tsx_field_name(uint64_t language, uint32_t field, uint8_t *out, size_t cap) {
    const char *name = ts.language_field_name_for_id((const TSLanguage *) (uintptr_t) language, (uint16_t) field);
    if (name == NULL) {
        return 0;
    }
    size_t len = strlen(name);
    memcpy(out, name, len < cap ? len : cap);
    return len;
}

/* The symbol of a node type, as queries find it; 0 when the grammar has none. */
uint32_t tsx_symbol_for_name(uint64_t language, const uint8_t *name, size_t len, int32_t named) {
    return ts.language_symbol_for_name((const TSLanguage *) (uintptr_t) language, (const char *) name, (uint32_t) len, named != 0);
}

/* The subtypes of a supertype: uint32 each. Returns their number (0 without tree-sitter 0.25). */
uint64_t tsx_subtypes(uint64_t language, uint32_t supertype, uint8_t *out, size_t cap) {
    if (ts.language_subtypes == NULL) {
        return 0;
    }
    uint32_t len = 0;
    const uint16_t *s = ts.language_subtypes((const TSLanguage *) (uintptr_t) language, (uint16_t) supertype, &len);
    uint32_t *r = (uint32_t *) out;
    for (uint32_t i = 0; i < len && i < cap / 4; i++) {
        r[i] = s[i];
    }
    return len;
}
