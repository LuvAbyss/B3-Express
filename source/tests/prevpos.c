/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* prevpos_patch on a hand-made vertex stage: gl_Position = cbuf14[0] */
#include "nx/gpu/vk/prevpos.h"
#include <stdio.h>
#include <stdlib.h>

#define OP(n, op) ((uint32_t)(n) << 16 | (op))
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) return printf("line %d: %s\n", __LINE__, #x), 1;                                                     \
    } while (0)
enum {
    VOID = 1,
    FN_T,
    F32,
    VEC4,
    U32,
    C0,
    ARRAY,
    BLOCK,
    P_BLOCK,
    P_VEC4,
    P_OUT,
    CB,
    POS,
    MAIN,
    LABEL,
    PTR,
    VAL,
    ZERO,
    BOUND
};
static uint32_t g_m[] = {
    0x07230203u, 0x10600u,  0,         BOUND,       0,         OP(2, 17), 1,             /* Capability Shader */
    OP(3, 14),   0,         1,                                                           /* MemoryModel */
    OP(7, 15),   0,         MAIN,      0x6e69616du, 0,         CB,        POS,           /* EntryPoint Vertex "main" */
    OP(4, 71),   POS,       11,        0,                                                /* BuiltIn Position */
    OP(4, 71),   CB,        34,        0,           OP(4, 71), CB,        33,        14, /* set 0, binding 14 */
    OP(4, 71),   ARRAY,     6,         16,          OP(3, 71), BLOCK,     2,         OP(5, 72), BLOCK,      0,
    35,          0,         OP(2, 19), VOID,        OP(3, 33), FN_T,      VOID,      OP(3, 22), F32,        32,
    OP(4, 23),   VEC4,      F32,       4,           OP(4, 21), U32,       32,        0,         OP(4, 43),  U32,
    C0,          4,         OP(4, 43), U32,         ZERO,      0,         OP(4, 28), ARRAY,     VEC4,       C0,
    OP(3, 30),   BLOCK,     ARRAY,     OP(4, 32),   P_BLOCK,   2,         BLOCK,     OP(4, 32), P_VEC4,     2,
    VEC4,        OP(4, 32), P_OUT,     3,           VEC4,      OP(4, 59), P_BLOCK,   CB,        2,          OP(4, 59),
    P_OUT,       POS,       3,         OP(5, 54),   VOID,      MAIN,      0,         FN_T,      OP(2, 248), LABEL,
    OP(6, 65),   P_VEC4,    PTR,       CB,          ZERO,      ZERO,      OP(4, 61), VEC4,      VAL,        PTR,
    OP(3, 62),   POS,       VAL,       OP(1, 253),  OP(1, 56)};
#define WORDS (sizeof g_m / sizeof *g_m)

static uint32_t* at(uint32_t* m, size_t words, uint32_t op, int nth) { /* the operands of the nth op */
    size_t i;
    for (i = 5; i < words; i += m[i] >> 16)
        if ((m[i] & 0xffffu) == op && !nth--) return m + i + 1;
    return NULL;
}

int main(void) {
    size_t n;
    uint32_t *o = prevpos_patch(g_m, WORDS, &n), *entry, *copy, *chain, *var;
    CHECK(o);
    entry = at(o, n, 15, 0);
    copy = at(o, n, 54, 1);
    CHECK(at(o, n, 54, 2) && !at(o, n, 54, 3) && entry[1] == at(o, n, 54, 2)[1]); /* original, copy, new main */
    CHECK(at(o, n, 57, 0)[2] == copy[1] && at(o, n, 57, 1)[2] == MAIN);           /* the copy runs first */
    chain = at(o, n, 65, 1);
    var = at(o, n, 59, 3); /* constant buffer, position, the output, last frame's bones */
    CHECK(at(o, n, 65, 0)[2] == CB && chain[2] == var[1] && chain[1] != PTR && var[1] >= BOUND);
    CHECK(at(o, n, 62, 1)[0] == POS && at(o, n, 62, 2)[0] == at(o, n, 59, 2)[1]);
    CHECK(o[3] > at(o, n, 57, 1)[1]);
    if (getenv("PREVPOS_OUT")) { /* for spirv-val */
        FILE* f = fopen(getenv("PREVPOS_OUT"), "wb");
        CHECK(f && fwrite(o, 4, n, f) == n && !fclose(f));
    }
    free(o);
    CHECK(!prevpos_patch(g_m, WORDS - 1, &n)); /* cut short */
    at(g_m, WORDS, 71, 2)[2] = 13;
    CHECK(!prevpos_patch(g_m, WORDS, &n)); /* no bones */
    at(g_m, WORDS, 71, 2)[2] = 14;
    at(g_m, WORDS, 61, 0)[-1] = OP(4, 400);
    CHECK(!prevpos_patch(g_m, WORDS, &n)); /* an instruction it doesn't know */
    puts("prevpos: passed");
    return 0;
}
