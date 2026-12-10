#!/usr/bin/env python3
"""The per-pixel renderer's last pass, as it is embedded
(core/rend/vulkan/raster_spv.inc): each of its modules reads a pixel's
fragments out of the fragment buffer at one place, once each, and sorts and
blends what it read without going back to the buffer; and the one without
SSAA empties the pixel's list itself (oit_final.frag), where the renderer
draws no pass of oit_clear.frag after it. Read from the SPIR-V words: a
function that takes an element of the fragment buffer (descriptor set 3,
binding 0) is the place they are read, and it is called from one place;
the module without SSAA writes the list heads' image (set 3, binding 2).

And a layer's modules (oit.frag's layer pass, rend/oit_layer.h), which put
a pixel together as the last pass does, with the same text: they read the
fragments at one place too and empty the pixel's list, keep nothing in the
lists - no atomic operation, so no place taken in the fragment buffer and
no list head exchanged - drop no fragment, and have the depth test before
the shader, so that a fragment behind what is there does none of it; the
last pass's module for the pixels a layer left has the stencil test before
the shader as well, and no other of the last pass's has.

    python3 tools/vulkan/oit_lists_check.py [raster_spv.inc]

Exits 1 with what is wrong. Run by tools/vulkan/vk_oit_lists.sh."""
import re
import sys

OP_FUNCTION, OP_FUNCTION_END, OP_FUNCTION_CALL = 54, 56, 57
OP_VARIABLE, OP_LOAD, OP_ACCESS_CHAIN, OP_IN_BOUNDS_ACCESS_CHAIN = 59, 61, 65, 66
OP_DECORATE, OP_IMAGE_WRITE = 71, 99
OP_EXECUTION_MODE, OP_IMAGE_TEXEL_POINTER, OP_KILL = 16, 60, 252
OP_ATOMIC_FIRST, OP_ATOMIC_LAST = 227, 242
MODE_EARLY_FRAGMENT_TESTS = 9
DEC_BINDING, DEC_SET = 33, 34

MODULES = ("OIT_FINAL_FRAG_S0", "OIT_FINAL_FRAG_S0_REST", "OIT_FINAL_FRAG_S1", "OIT_FINAL_FRAG_S1_SUMS", "OIT_FINAL_FRAG_S2")
EARLY_MODULES = ("OIT_FINAL_FRAG_S0_REST", "OIT_FRAG_G0_P3_R0", "OIT_FRAG_G1_P3_R0")
LAYER_MODULES = ("OIT_FRAG_G0_P3_R0", "OIT_FRAG_G1_P3_R0")


def modules(text):
    found = {}
    for m in re.finditer(r"static const u32 raster_spv_(\w+)\[\] = \{(.*?)\};", text, re.S):
        found[m.group(1)] = [int(w, 16) for w in re.findall(r"0x([0-9a-fA-F]+)", m.group(2))]
    return found


def instructions(words):
    i = 5
    while i < len(words):
        count = words[i] >> 16
        if count == 0:
            raise ValueError("an instruction of no words")
        yield words[i] & 0xFFFF, words[i + 1:i + count]
        i += count


def check(name, words):
    sets, bindings = {}, {}
    for op, ops in instructions(words):
        if op == OP_DECORATE and ops[1] == DEC_SET:
            sets[ops[0]] = ops[2]
        elif op == OP_DECORATE and ops[1] == DEC_BINDING:
            bindings[ops[0]] = ops[2]
    fragments = [v for v in sets if sets[v] == 3 and bindings.get(v) == 0]
    heads = [v for v in sets if sets[v] == 3 and bindings.get(v) == 2]
    if len(fragments) != 1 or len(heads) != 1:
        return ["%s: the fragment buffer or the list heads not found" % name]
    fragments, heads = fragments[0], heads[0]
    readers, calls, loaded, head_writes = set(), [], {}, 0
    function = None
    for op, ops in instructions(words):
        if op == OP_FUNCTION:
            function = ops[1]
        elif op == OP_FUNCTION_END:
            function = None
        elif op in (OP_ACCESS_CHAIN, OP_IN_BOUNDS_ACCESS_CHAIN) and ops[2] == fragments:
            readers.add(function)
        elif op == OP_FUNCTION_CALL:
            calls.append(ops[2])
        elif op == OP_LOAD:
            loaded[ops[1]] = ops[2]
        elif op == OP_IMAGE_WRITE and loaded.get(ops[0]) == heads:
            head_writes += 1
    wrong = []
    sites = sum(1 for c in calls if c in readers)
    if not readers or sites != 1:
        wrong.append("%s: the fragments are read at %d places (one: read once, sorted and blended from what was read)"
                     % (name, sites))
    want = 1 if name in ("OIT_FINAL_FRAG_S0", "OIT_FINAL_FRAG_S0_REST") or name in LAYER_MODULES else 0
    if head_writes != want:
        wrong.append("%s: writes the list heads at %d places (%d: %s)" % (name, head_writes, want,
                     "the lists emptied where they are read, not by a pass of their own" if want
                     else "SSAA's lists emptied by a pass of their own"))
    if name in LAYER_MODULES:
        ops_seen = [op for op, _ in instructions(words)]
        atomics = sum(1 for op in ops_seen if OP_ATOMIC_FIRST <= op <= OP_ATOMIC_LAST or op == OP_IMAGE_TEXEL_POINTER)
        if atomics:
            wrong.append("%s: %d atomic operations (none: a layer keeps nothing in the lists)" % (name, atomics))
        if OP_KILL in ops_seen:
            wrong.append("%s: drops fragments (none: the pixel is put together without the layer's)" % name)
    early = any(op == OP_EXECUTION_MODE and ops[1] == MODE_EARLY_FRAGMENT_TESTS for op, ops in instructions(words))
    if early != (name in EARLY_MODULES):
        wrong.append("%s: the depth and stencil tests %s before the shader" % (name, "are" if early else "are not"))
    return wrong


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "core/rend/vulkan/raster_spv.inc"
    with open(path) as f:
        found = modules(f.read())
    wrong = []
    for name in MODULES + LAYER_MODULES:
        if name not in found:
            wrong.append("%s: not in %s" % (name, path))
            continue
        wrong += check(name, found[name])
    for w in wrong:
        print("  FAIL: " + w)
    if wrong:
        sys.exit(1)
    print("oit_lists_check: the last pass reads each fragment once; without SSAA it empties the lists itself; "
          "a layer the same, keeping nothing in the lists")


if __name__ == "__main__":
    main()
