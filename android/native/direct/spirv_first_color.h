// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 S2Arm contributors
#pragma once

#include "../../../graphics/third_party/spirv_cross/spirv.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
    FIRST_COLOR_WORD_MAX = 32768,
    FIRST_COLOR_BOUND_MAX = 8192,
    FIRST_COLOR_XYZW = 0,
    FIRST_COLOR_XY = 2,
    FIRST_COLOR_XYZ = 3,
    FIRST_COLOR_ATTR_MASK = 31,
    FIRST_COLOR_WIDTH_SHIFT = 5,
};

enum { FC_UNKNOWN, FC_ZERO, FC_ONE, FC_ATTRIBUTE };

typedef struct {
    uint8_t lane[4];
} first_color_value;

typedef struct {
    uint32_t type, pointee, root, index[2], literal;
    first_color_value value;
    uint8_t width, depth, attr, variable, storage, has_literal, split_location;
    uint32_t builtin;
} first_color_id;

typedef struct {
    uint32_t target[2];
    uint16_t incoming;
    uint8_t defined, written, guaranteed, returns;
} first_color_block;

typedef struct {
    uint32_t type, member;
} first_color_member;

static inline int first_color_capability(uint32_t cap, int vertex) {
    switch (cap) {
    case SpvCapabilityShader:
    case SpvCapabilityGroupNonUniformBallot: case SpvCapabilityGroupNonUniformShuffle:
    case SpvCapabilityGroupNonUniformVote: case SpvCapabilityGroupNonUniformArithmetic:
    case SpvCapabilityImageBuffer: case SpvCapabilityImageGatherExtended:
    case SpvCapabilityImageQuery: case SpvCapabilitySampledBuffer:
        return 1;
    case SpvCapabilityDrawParameters:
        return vertex;
    default:
        return 0;
    }
}

static inline uint32_t first_color_root(const first_color_id *id, uint32_t ptr) {
    return id[ptr].root ? id[ptr].root : ptr;
}

static inline uint8_t first_color_width(const first_color_id *id, uint32_t ptr) {
    return id[id[id[ptr].type].pointee].width;
}

static inline void first_color_chain(first_color_id *id, const uint32_t *p, unsigned n, uint32_t bound) {
    const first_color_id *base = &id[p[3]];
    first_color_id *out = &id[p[2]];
    out->root = first_color_root(id, p[3]);
    out->type = p[1];
    out->depth = base->depth;
    memcpy(out->index, base->index, sizeof out->index);
    for (unsigned k = 4; k < n && out->depth < 3; k++, out->depth++) {
        if (out->depth < 2)
            out->index[out->depth] = p[k] < bound && id[p[k]].has_literal ? id[p[k]].literal : UINT32_MAX;
    }
}

static inline int first_color_member_ptr(const first_color_id *id, uint32_t root, uint32_t ptr,
                                         first_color_member member) {
    return member.type && id[id[root].type].pointee == member.type &&
           id[ptr].depth && id[ptr].index[0] == member.member;
}

static inline first_color_value first_color_load(const first_color_id *id, uint32_t ptr, unsigned width,
                                                 first_color_member pos, first_color_value position) {
    const uint32_t root = first_color_root(id, ptr);
    const first_color_id *base = &id[root], *ref = &id[ptr];
    first_color_value value = {0};
    unsigned depth = ref->depth, offset = depth ? ref->index[0] : 0;
    unsigned base_width = first_color_width(id, root);
    if (base->builtin == SpvBuiltInPosition + 1 || first_color_member_ptr(id, root, ptr, pos)) {
        if (root != ptr && base->builtin != SpvBuiltInPosition + 1) {
            depth--;
            offset = depth ? ref->index[1] : 0;
        }
        base_width = 4;
        value = position;
    } else if (!base->builtin && !base->split_location && base->attr && base->storage == SpvStorageClassInput) {
        for (unsigned k = 0; k < base_width; k++)
            value.lane[k] = (uint8_t)(FC_ATTRIBUTE + (base->attr - 1) * 4 + k);
    } else if (base->storage == SpvStorageClassFunction || base->storage == SpvStorageClassPrivate) {
        value = base->value;
    }
    if (!width || offset >= base_width || width > base_width - offset || depth > 1) return (first_color_value){0};
    if (depth == 1 && width != 1) return (first_color_value){0};
    first_color_value lanes = {0};
    memcpy(lanes.lane, value.lane + offset, width);
    return lanes;
}

static inline int first_color_store(first_color_id *id, uint32_t ptr, uint32_t value, int vertex,
                                   first_color_member pos, first_color_member point,
                                   first_color_value *position, first_color_block *block) {
    const uint32_t root = first_color_root(id, ptr);
    first_color_id *base = &id[root];
    const first_color_id *ref = &id[ptr];
    if (!base->variable) return 0;
    const unsigned depth = ref->depth, width = first_color_width(id, ptr);
    if (base->storage != SpvStorageClassOutput) {
        if (base->storage != SpvStorageClassFunction && base->storage != SpvStorageClassPrivate) return 0;
        if (vertex) {
            const unsigned slot = ref->index[0];
            if (depth == 0) base->value = id[value].value;
            else if (depth == 1 && width == 1 && slot < first_color_width(id, root))
                base->value.lane[slot] = id[value].value.lane[0];
            else base->value = (first_color_value){0};
        }
        return 1;
    }
    if (!vertex) {
        if (base->builtin || base->split_location || base->attr != 1 || first_color_width(id, root) != 4) return 0;
        if (!depth && width == 4) block->written = 15;
        else if (depth == 1 && ref->index[0] < 4 && width == 1)
            block->written |= (uint8_t)(1u << ref->index[0]);
        else return 0;
        return 1;
    }
    const int pos_member = first_color_member_ptr(id, root, ptr, pos);
    if (!pos_member && base->builtin != SpvBuiltInPosition + 1) {
        // PointSize 对运行时允许的三角形无影响，其它内建输出可能改变覆盖。
        return (base->attr && !base->builtin && !base->split_location) ||
               (width == 1 && ((base->builtin == SpvBuiltInPointSize + 1 && !depth) ||
                               (depth == 1 && first_color_member_ptr(id, root, ptr, point))));
    }
    const unsigned components = depth - pos_member;
    if (!components && width == 4) *position = id[value].value;
    else if (components == 1 && width == 1 && ref->index[pos_member] < 4)
        position->lane[ref->index[pos_member]] = id[value].value.lane[0];
    else return 0;
    return 1;
}

static inline int first_color_position(first_color_value pos) {
    const unsigned x = pos.lane[0];
    if (x < FC_ATTRIBUTE || (x - FC_ATTRIBUTE) % 4 || pos.lane[1] != x + 1) return 0;
    unsigned width;
    if (pos.lane[2] == x + 2 && pos.lane[3] == x + 3) width = FIRST_COLOR_XYZW;
    else if (pos.lane[2] == x + 2 && pos.lane[3] == FC_ONE) width = FIRST_COLOR_XYZ;
    else if (pos.lane[2] == FC_ZERO && pos.lane[3] == FC_ONE) width = FIRST_COLOR_XY;
    else return 0;
    return (int)(((x - FC_ATTRIBUTE) / 4 + 1) | (width << FIRST_COLOR_WIDTH_SHIFT));
}

static inline int first_color_fragment(first_color_block *blocks, uint16_t *order,
                                       unsigned count) {
    // 按入边交集传递通道掩码。只有所有可达出口都写满、且整个 CFG 无回边才成立。
    for (unsigned i = 0; i < count; i++) {
        first_color_block *b = &blocks[order[i]];
        b->guaranteed = 15;
        for (unsigned k = 0; k < 2 && b->target[k]; k++) {
            first_color_block *dst = &blocks[b->target[k]];
            if (!dst->defined) return 0;
            dst->incoming++;
        }
    }
    if (blocks[order[0]].incoming) return 0;
    // 标签自然顺序不保证拓扑顺序，工作队列复用已确认的标签表。
    for (unsigned i = 1; i < count; i++)
        if (!blocks[order[i]].incoming) return 0;
    unsigned end = 1, returned = 0;
    blocks[order[0]].guaranteed = 0;
    for (unsigned i = 0; i < end; i++) {
        const first_color_block *b = &blocks[order[i]];
        const unsigned mask = b->guaranteed | b->written;
        if (b->returns) {
            if (mask != 15) return 0;
            returned++;
        }
        for (unsigned k = 0; k < 2 && b->target[k]; k++) {
            const uint32_t target = b->target[k];
            first_color_block *dst = &blocks[target];
            dst->guaranteed &= (uint8_t)mask;
            if (--dst->incoming == 0) order[end++] = (uint16_t)target;
        }
    }
    return end == count && returned > 0;
}

// VS 返回属性位置 + 1 与证明的直通分量，FS 返回 1。不能证明则返回 0。
static inline int s2a_spirv_first_color(const void *blob, size_t bytes, int vertex) {
    if (!blob || bytes % sizeof(uint32_t)) return 0;
    const uint32_t *w = blob;
    const size_t words = bytes / sizeof *w;
    if (words < 5 || words > FIRST_COLOR_WORD_MAX || w[0] != SpvMagicNumber ||
        w[3] < 2 || w[3] > FIRST_COLOR_BOUND_MAX) return 0;
    const uint32_t bound = w[3];
    first_color_id *id = calloc(bound, sizeof *id);
    first_color_block *blocks = vertex ? NULL : calloc(bound, sizeof *blocks);
    uint16_t *order = vertex ? NULL : calloc(bound, sizeof *order);
    int result = 0;
    if (!id || (!vertex && (!order || !blocks))) goto done;

    uint32_t entry = 0, active = 0;
    unsigned memory_model = 0, labels = 0, functions = 0, closed = 0;
    first_color_value position = {0};
    first_color_member pos = {0}, point = {0};
    for (size_t i = 5; i < words;) {
        const uint32_t *p = w + i;
        const unsigned n = p[0] >> 16, op = p[0] & 0xffffu;
        if (!n || n > words - i) goto done;
        i += n;
#define ID(k) ((k) < n && p[k] && p[k] < bound)
        if (op >= SpvOpAtomicLoad && op <= SpvOpAtomicXor) goto done;
        switch (op) {
        case SpvOpCapability:
            if (n != 2 || !first_color_capability(p[1], vertex)) goto done;
            break;
        case SpvOpMemoryModel:
            if (n != 3 || p[1] != SpvAddressingModelLogical || p[2] != SpvMemoryModelGLSL450 ||
                ++memory_model != 1) goto done;
            break;
        case SpvOpExtension: case SpvOpDecorateId: case SpvOpDecorationGroup:
        case SpvOpFunctionCall: case SpvOpKill: case SpvOpTerminateInvocation:
        case SpvOpDemoteToHelperInvocation: case SpvOpUnreachable:
        case SpvOpCopyMemory: case SpvOpCopyMemorySized: case SpvOpImageWrite:
        case SpvOpAtomicFlagTestAndSet: case SpvOpAtomicFlagClear: case SpvOpExecutionModeId:
        case SpvOpLoopMerge: case SpvOpSwitch:
            goto done;
        case SpvOpEntryPoint:
            if (!ID(2) || n < 5 || entry ||
                p[1] != (vertex ? SpvExecutionModelVertex : SpvExecutionModelFragment) ||
                memcmp(p + 3, "main\0\0\0", 8)) goto done;
            entry = p[2];
            break;
        case SpvOpExecutionMode:
            // 普通首笔路径只接受无深度/模板附件的单样本颜色目标。
            if (vertex || n != 3 || p[1] != entry ||
                (p[2] != SpvExecutionModeOriginUpperLeft && p[2] != SpvExecutionModeEarlyFragmentTests)) goto done;
            break;
        case SpvOpDecorate:
            if (!ID(1) || n < 3) goto done;
            if (p[2] == SpvDecorationLocation && n == 4 && p[3] < 16) id[p[1]].attr = (uint8_t)(p[3] + 1);
            if (p[2] == SpvDecorationBuiltIn) {
                if (n != 4 || p[3] == UINT32_MAX) goto done;
                id[p[1]].builtin = p[3] + 1;
            }
            if (p[2] == SpvDecorationIndex || p[2] == SpvDecorationComponent) id[p[1]].split_location = 1;
            break;
        case SpvOpMemberDecorate:
            if (!ID(1) || n < 4) goto done;
            if (vertex && p[3] == SpvDecorationBuiltIn && n == 5) {
                first_color_member *member = p[4] == SpvBuiltInPosition ? &pos :
                                             p[4] == SpvBuiltInPointSize ? &point : NULL;
                if (member) {
                    if (member->type) goto done;
                    *member = (first_color_member){p[1], p[2]};
                }
            }
            break;
        case SpvOpTypeFloat:
            if (!ID(1) || n != 3) goto done;
            id[p[1]].width = p[2] == 32;
            break;
        case SpvOpTypeVector:
            if (!ID(1) || !ID(2) || n != 4 || p[3] < 2 || p[3] > 4) goto done;
            if (id[p[2]].width == 1) id[p[1]].width = (uint8_t)p[3];
            break;
        case SpvOpTypePointer:
            if (!ID(1) || !ID(3) || n != 4) goto done;
            id[p[1]].pointee = p[3];
            break;
        case SpvOpConstant:
            if (!ID(1) || !ID(2)) goto done;
            if (n == 4) {
                id[p[2]].has_literal = 1;
                id[p[2]].literal = p[3];
                if (vertex && id[p[1]].width == 1)
                    id[p[2]].value.lane[0] = p[3] == 0 ? FC_ZERO : p[3] == 0x3f800000 ? FC_ONE : FC_UNKNOWN;
            }
            break;
        case SpvOpVariable:
            if (!ID(1) || !ID(2) || n < 4 || p[3] > UINT8_MAX) goto done;
            id[p[2]].type = p[1]; id[p[2]].storage = (uint8_t)p[3]; id[p[2]].variable = 1;
            break;
        case SpvOpFunction:
            if (!ID(2) || n != 5 || p[2] != entry || ++functions != 1) goto done;
            break;
        case SpvOpFunctionEnd:
            if (n != 1 || !functions || !labels || active || closed) goto done;
            closed = 1;
            break;
        case SpvOpLabel:
            if (!ID(1) || n != 2 || active || !functions || closed ||
                (vertex && labels) || (!vertex && blocks[p[1]].defined)) goto done;
            active = p[1];
            if (!vertex) {
                blocks[active].defined = 1;
                order[labels] = (uint16_t)active;
            }
            labels++;
            break;
        case SpvOpAccessChain: case SpvOpInBoundsAccessChain:
            if (!ID(1) || !ID(2) || !ID(3) || n < 5 || !id[first_color_root(id, p[3])].variable) goto done;
            first_color_chain(id, p, n, bound);
            break;
        case SpvOpLoad:
            if (!ID(1) || !ID(2) || !ID(3)) goto done;
            if (vertex && n == 4)
                id[p[2]].value = first_color_load(id, p[3], id[p[1]].width, pos, position);
            break;
        case SpvOpCompositeExtract:
            if (vertex && n == 5 && ID(1) && ID(2) && ID(3) && id[p[1]].width == 1 && p[4] < 4)
                id[p[2]].value.lane[0] = id[p[3]].value.lane[p[4]];
            break;
        case SpvOpConstantComposite: case SpvOpCompositeConstruct:
            if (vertex && ID(1) && ID(2) && id[p[1]].width > 1 && n == 3u + id[p[1]].width) {
                for (unsigned k = 3; k < n; k++) {
                    if (!ID(k)) goto done;
                    id[p[2]].value.lane[k - 3] = id[p[k]].value.lane[0];
                }
            }
            break;
        case SpvOpCopyObject:
            if (vertex && n == 4 && ID(1) && ID(2) && ID(3) && id[p[1]].width)
                id[p[2]].value = id[p[3]].value;
            break;
        case SpvOpStore:
            if (!active || n != 3 || !ID(1) || !ID(2) ||
                !first_color_store(id, p[1], p[2], vertex, pos, point, &position,
                                   vertex ? NULL : &blocks[active])) goto done;
            break;
        case SpvOpBranch: case SpvOpBranchConditional:
            if (vertex || !active) goto done;
            if (op == SpvOpBranch) {
                if (n != 2 || !ID(1)) goto done;
                blocks[active].target[0] = p[1];
            } else {
                if ((n != 4 && n != 6) || !ID(1) || !ID(2) || !ID(3)) goto done;
                blocks[active].target[0] = p[2];
                blocks[active].target[1] = p[3] != p[2] ? p[3] : 0;
            }
            active = 0;
            break;
        case SpvOpReturn:
            if (!active || n != 1) goto done;
            if (!vertex) blocks[active].returns = 1;
            active = 0;
            break;
        default:
            break;
        }
#undef ID
    }
    if (memory_model == 1 && closed == 1)
        result = vertex ? first_color_position(position) : first_color_fragment(blocks, order, labels);
done:
    free(order);
    free(blocks);
    free(id);
    return result;
}
