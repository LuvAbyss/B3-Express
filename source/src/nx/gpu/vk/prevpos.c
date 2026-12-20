/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* Motion vectors need where a vertex was a frame ago. The game's vertex stages can tell: run once with the last frame's
   bones and camera, once with this frame's. The translated SPIR-V of such a stage is one function, which is copied with
   new ids for what it defines, and the copy reads two buffers of a set of its own in place of constant buffers 3 (the
   camera) and 14 (the bones). A new entry point calls the copy, keeps the position it wrote as an output, and calls the
   original, which writes every output again. So the position is computed by the very instructions the game's draw has,
   and is Invariant: a pass over the game's depth with the test at EQUAL finds its pixels */
#include "nx/gpu/vk/prevpos.h"
#include <stdlib.h>
#include <string.h>

enum {
    OP_EXT_INST = 12,
    OP_ENTRY_POINT = 15,
    OP_EXECUTION_MODE = 16,
    OP_TYPE_POINTER = 32,
    OP_FUNCTION = 54,
    OP_FUNCTION_END = 56,
    OP_FUNCTION_CALL = 57,
    OP_VARIABLE = 59,
    OP_LOAD = 61,
    OP_STORE = 62,
    OP_ACCESS_CHAIN = 65,
    OP_DECORATE = 71,
    OP_CONSTRUCT = 80,
    OP_EXTRACT = 81,
    OP_INSERT = 82,
    OP_SAMPLE_EXPLICIT_LOD = 88,
    OP_LOOP_MERGE = 246,
    OP_SELECTION_MERGE = 247,
    OP_LABEL = 248,
    OP_BRANCH = 249,
    OP_BRANCH_COND = 250,
    OP_SWITCH = 251,
    OP_RETURN = 253
};
enum { DECO_BUILTIN = 11, DECO_LOCATION = 30, DECO_BINDING = 33, DECO_SET = 34 };

/* an instruction a function may hold: which of its operands are ids, as a mask with the last bit standing for all that
   follow. 0 for one not known here. *result: the operand that is its result, -1 without one */
static uint32_t ids_of(uint32_t op, int* result) {
    *result = 1;
    switch (op) {
        case OP_EXT_INST: return ~8u;
        case OP_FUNCTION: return 1u | 2u | 8u;
        case OP_VARIABLE: return ~4u;
        case OP_LOAD: return 7u;
        case OP_EXTRACT: return 7u;
        case OP_INSERT: return 15u;
        case OP_SAMPLE_EXPLICIT_LOD: return ~16u;
        case OP_ACCESS_CHAIN:
        case OP_CONSTRUCT: return ~0u;
        case OP_STORE: return *result = -1, 3u;
        case OP_LOOP_MERGE: return *result = -1, 3u;
        case OP_SELECTION_MERGE: return *result = -1, 1u;
        case OP_BRANCH: return *result = -1, 1u;
        case OP_BRANCH_COND: return *result = -1, 7u;
        case OP_SWITCH: return *result = -1, 3u; /* and every second one after, below */
        case OP_LABEL: return *result = 0, 1u;
        case OP_RETURN:
        case OP_FUNCTION_END: return *result = -1, ~0u;
        default: /* conversions, arithmetic, comparisons, bit operations */ return op >= 109 && op <= 205 ? ~0u : 0;
    }
}
static int is_id(uint32_t op, uint32_t mask, uint32_t i) {
    if (op == OP_SWITCH && i >= 2) return i & 1; /* literal, label, literal, label */
    return mask >> (i < 31 ? i : 31) & 1;
}

static uint32_t* put(uint32_t* o, uint32_t op, uint32_t n, const uint32_t* a) {
    *o++ = (n + 1) << 16 | op;
    memcpy(o, a, n * sizeof *a);
    return o + n;
}
#define PUT(op, ...)                                                                                                   \
    do {                                                                                                               \
        const uint32_t a_[] = {__VA_ARGS__};                                                                           \
        o = put(o, op, sizeof a_ / sizeof a_[0], a_);                                                                  \
    } while (0)

uint32_t* prevpos_patch(const uint32_t* w, size_t words, size_t* out_words) {
    uint32_t bound, entry = 0, pos = 0, pos_type = 0, pos_value = 0, cb[2] = {0, 0}, cb_type[2] = {0, 0};
    uint32_t void_type = 0, fn_type = 0, next, main_id, was_out, k, at_location[2] = {0, 0}; /* an input, an output */
    uint32_t *map = NULL, *out = NULL, *o;
    size_t i, body = 0, body_end = 0, first_deco = 0;
    int res;
    if (words < 5 || w[0] != 0x07230203u) return NULL;
    bound = w[3];
    for (i = 5; i < words; i += w[i] >> 16) {
        uint32_t n = w[i] >> 16, op = w[i] & 0xffffu;
        const uint32_t* a = w + i + 1;
        if (!n || i + n > words) return NULL;
        if (op == OP_ENTRY_POINT) {
            if (entry) return NULL;
            entry = a[1];
        } else if (op == OP_DECORATE) {
            if (!first_deco) first_deco = i;
            if (n >= 4 && a[1] == DECO_BUILTIN && a[2] == 0) pos = a[0];
            if (n >= 4 && a[1] == DECO_BINDING && a[2] == PREVPOS_CAMERA) cb[0] = a[0];
            if (n >= 4 && a[1] == DECO_BINDING && a[2] == PREVPOS_BONES) cb[1] = a[0];
            if (n >= 4 && a[1] == DECO_LOCATION && a[2] == PREVPOS_LOCATION) at_location[at_location[0] != 0] = a[0];
        } else if (op == OP_FUNCTION) {
            if (body || a[1] != entry) return NULL;
            body = i;
            void_type = a[0];
            fn_type = a[3];
        } else if (op == OP_FUNCTION_END)
            body_end = i + n;
        else if (op == OP_VARIABLE && !body) {
            if (a[1] == pos) pos_type = a[0];
            if (a[2] == 3 && (a[1] == at_location[0] || a[1] == at_location[1])) return NULL; /* an output there */
            for (k = 0; k < 2; k++)
                if (a[1] == cb[k]) cb_type[k] = a[0];
        }
    }
    if (!body || body_end != words || !cb[1] || !cb_type[1] || !pos_type || (cb[0] && !cb_type[0])) return NULL;
    for (i = 5; i < body; i += w[i] >> 16)
        if ((w[i] & 0xffffu) == OP_TYPE_POINTER && w[i + 1] == pos_type) pos_value = w[i + 3];
    map = calloc(bound, sizeof *map);
    out = malloc((words + (words - body) + 128) * sizeof *out);
    if (!pos_value || !map || !out) goto fail;
    next = bound;
    for (i = body; i < words; i += w[i] >> 16) { /* what the function defines gets a new id in the copy */
        if (!ids_of(w[i] & 0xffffu, &res)) goto fail;
        if (res < 0) continue;
        if ((w[i] >> 16) < (uint32_t)res + 2 || w[i + 1 + (uint32_t)res] >= bound) goto fail;
        map[w[i + 1 + (uint32_t)res]] = next++;
    }
    main_id = next++;
    was_out = next++;
    for (k = 0; k < 2; k++)
        if (cb[k]) map[cb[k]] = next++;

    o = out;
    memcpy(o, w, 5 * sizeof *o);
    o += 5;
    for (i = 5; i < body; i += w[i] >> 16) {
        uint32_t n = w[i] >> 16, op = w[i] & 0xffffu, *at = o;
        if (i == first_deco) {
            PUT(OP_DECORATE, was_out, DECO_LOCATION, PREVPOS_LOCATION);
            for (k = 0; k < 2; k++)
                if (cb[k]) {
                    PUT(OP_DECORATE, map[cb[k]], DECO_SET, PREVPOS_SET);
                    PUT(OP_DECORATE, map[cb[k]], DECO_BINDING, k);
                }
            at = o;
        }
        memcpy(o, w + i, n * sizeof *o);
        o += n;
        if (op == OP_ENTRY_POINT) {
            at[2] = main_id;
            *o++ = was_out;
            for (k = 0; k < 2; k++)
                if (cb[k]) *o++ = map[cb[k]];
            at[0] = (uint32_t)(o - at) << 16 | op;
        } else if (op == OP_EXECUTION_MODE && at[1] == entry)
            at[1] = main_id;
    }
    PUT(OP_VARIABLE, pos_type, was_out, 3 /* Output */);
    for (k = 0; k < 2; k++)
        if (cb[k]) PUT(OP_VARIABLE, cb_type[k], map[cb[k]], 2 /* Uniform */);
    memcpy(o, w + body, (words - body) * sizeof *o);
    o += words - body;
    for (i = body; i < words; i += w[i] >> 16) {
        uint32_t n = w[i] >> 16, op = w[i] & 0xffffu, mask = ids_of(op, &res), j;
        *o++ = w[i];
        for (j = 0; j + 1 < n; j++) {
            uint32_t v = w[i + 1 + j];
            if (is_id(op, mask, j)) {
                if (v >= bound) goto fail;
                if (map[v]) v = map[v];
            }
            *o++ = v;
        }
    }
    PUT(OP_FUNCTION, void_type, main_id, 0, fn_type);
    PUT(OP_LABEL, next);
    PUT(OP_FUNCTION_CALL, void_type, next + 1, map[entry]);
    PUT(OP_LOAD, pos_value, next + 2, pos);
    PUT(OP_STORE, was_out, next + 2);
    PUT(OP_FUNCTION_CALL, void_type, next + 3, entry);
    *o++ = 1u << 16 | OP_RETURN;
    *o++ = 1u << 16 | OP_FUNCTION_END;
    out[3] = next + 4;
    free(map);
    *out_words = (size_t)(o - out);
    return out;
fail:
    free(map);
    free(out);
    return NULL;
}
