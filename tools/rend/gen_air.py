#!/usr/bin/env python3
"""gen_air.py: the Metal renderer's shaders, SPIR-V modules, as AIR.

   OPT=<opt of LLVM 3.5> gen_air.py <work dir> <name> ...

tools/rend/kernels_air.sh runs it. The work dir has <name>.spv, one function
each with nothing it calls (spirv-opt has inlined it), and gets

   <name>.macos.metallib, <name>.ios.metallib   the libraries
   <name>.ll                                    the AIR as text, to read

There is no Metal source: the SPIR-V is translated to AIR, the Apple
Intermediate Representation, which is LLVM IR with functions and metadata
of Apple's, and that is put in the .metallib container Metal loads. It is
the AIR of Metal 1.1, for macOS 10.11, iOS 9 and tvOS 9 and later, and of
Metal 1.2, a year later each, for a fragment function that writes to
buffers; a system takes the AIR of every one before it. An instruction this does not know
stops it: nothing is guessed.

OPT names the opt of LLVM 3.5: Apple's bitcode was of that age then, and
what a later LLVM writes such a system cannot read
(tools/metal/build_opt.sh). It has to be built without optimization:
GCC 13 and clang 18 make of that source at -O2 an opt that no longer folds
constants, and main() below refuses one that does not.

Where a binding goes (rend/metal/mtl_context.c):
  a vertex function    buffer 0 the vertices, 1 its uniforms
  a kernel             buffer 0 set 0's one buffer, 1 + its binding set 1's
  a fragment function  buffer 0 its uniforms (set 0, binding 1; or 8, the
                       HDR output's),
                       1 the push constants,
                       2 + its binding a storage buffer;
                       a texture, and its sampler, at its binding
The sets make no difference: no two bindings of a kind have one number.

Clip space's y points up in Metal and down in Vulkan, so a vertex
function's position is handed over with y negated. The arithmetic is
Vulkan's: no fast math, nothing fused. gl_FragCoord is the sample's where
the function is run at each sample (some input of it is "sample").
"""

import hashlib
import os
import re
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

# Name, triple, SDK version and the container's platform. Apple's compiler
# makes tvOS 9 the same as iOS 9.
TARGETS = (
    ("macos", "air64-apple-macosx10.11.0", (11, 1), 0x8001),
    ("ios",   "air64-apple-ios9.0.0",      (14, 2), 0x0001),
)
# ...of a fragment function that writes to a buffer, which is of Metal 1.2
WRITING = {"macos": "air64-apple-macosx10.12.0", "ios": "air64-apple-ios10.0.0"}
# ...and of one with atomics, which is made twice: as above, and for the
# systems with Metal 2.0, which are given this one. The compiler of a Mac of
# today ends on atomics in the AIR of Metal 1.
LATER = {"macos": "air64-apple-macosx10.13.0", "ios": "air64-apple-ios11.0.0"}

LAYOUT = ("e-p:64:64:64-i1:8:8-i8:8:8-i16:16:16-i32:32:32-i64:64:64"
          "-f32:32:32-f64:64:64-v16:16:16-v24:32:32-v32:32:32-v48:64:64"
          "-v64:64:64-v96:128:128-v128:128:128-v192:256:256-v256:256:256"
          "-v512:512:512-v1024:1024:1024-n8:16:32")

FUNCTION_ATTRS = (
    '"correctly-rounded-divide-sqrt-fp-math"="false" '
    '"disable-tail-calls"="false" "less-precise-fpmad"="false" '
    '"no-infs-fp-math"="false" "no-jump-tables"="false" '
    '"no-nans-fp-math"="false" "no-signed-zeros-fp-math"="false" '
    '"no-trapping-math"="true" "stack-protector-buffer-size"="8" '
    '"unsafe-fp-math"="false" "use-soft-float"="false"')

SC_UNIFORM_CONSTANT, SC_INPUT, SC_UNIFORM, SC_OUTPUT, SC_WORKGROUP = 0, 1, 2, 3, 4
SC_FUNCTION, SC_PUSH = 7, 9

BUILTINS = {        # of a function's arguments: (metadata, type's name)
    42: ('!"air.vertex_id"', "uint"),
    15: ('!"air.position", !"air.center", !"air.no_perspective"', "float4"),
    18: ('!"air.sample_id"', "uint"),
    24: ('!"air.threadgroups_per_grid"', "uint3"),
    26: ('!"air.threadgroup_position_in_grid"', "uint3"),
    27: ('!"air.thread_position_in_threadgroup"', "uint3"),
    28: ('!"air.thread_position_in_grid"', "uint3"),
    29: ('!"air.thread_index_in_threadgroup"', "uint"),
}

# MTLDataType, for the container's list of vertex attributes
DATA_TYPES = {"float": 3, "float2": 4, "float3": 5, "float4": 6,
              "int": 29, "int2": 30, "int3": 31, "int4": 32,
              "uint": 33, "uint2": 34, "uint3": 35, "uint4": 36}


# SPIR-V instructions LLVM has as they are
BINARY = {128: "add", 129: "fadd", 130: "sub", 131: "fsub", 132: "mul", 133: "fmul",
          134: "udiv", 135: "sdiv", 136: "fdiv", 137: "urem", 138: "srem",
          166: "or", 167: "and", 194: "lshr", 195: "ashr", 196: "shl", 197: "or",
          198: "xor", 199: "and"}
COMPARE = {164: "icmp eq", 165: "icmp ne", 170: "icmp eq", 171: "icmp ne",
           172: "icmp ugt", 173: "icmp sgt", 174: "icmp uge", 175: "icmp sge",
           176: "icmp ult", 177: "icmp slt", 178: "icmp ule", 179: "icmp sle",
           180: "fcmp oeq", 182: "fcmp one", 183: "fcmp une", 184: "fcmp olt",
           186: "fcmp ogt", 188: "fcmp ole", 190: "fcmp oge"}


class Unsupported(Exception):
    pass


def fail(why):
    raise SystemExit("gen_air.py: " + why)


def floatbits(bits):
    """a float's bits as LLVM writes a float, which is as a double"""
    value = struct.unpack("<f", struct.pack("<I", bits))[0]
    if value != value:
        return "0x%016X" % (((bits >> 31) << 63) | (0x7ff << 52)
                            | ((bits & 0x7fffff) << 29))
    return "0x%016X" % struct.unpack("<Q", struct.pack("<d", value))


def floatstr(value):
    return floatbits(struct.unpack("<I", struct.pack("<f", value))[0])


# ---- SPIR-V, as much of it as the shaders have ---------------------------

class Type:
    def __init__(self, kind, elem=None, count=0, ident=0, members=(),
                 signed=False, image=None):
        self.kind    = kind      # void bool int float vector matrix array ...
        self.elem    = elem
        self.count   = count
        self.ident   = ident
        self.members = members
        self.signed  = signed
        self.image   = image     # (dimension, multisampled, 1 sampled 2 storage)

    def ir(self):
        if self.kind == "float":
            return "float"
        if self.kind == "int":
            return "i32"
        if self.kind == "bool":
            return "i1"
        if self.kind == "vector":
            return "<%d x %s>" % (self.count, self.elem.ir())
        if self.kind in ("matrix", "array"):
            return "[%d x %s]" % (self.count, self.elem.ir())
        if self.kind == "struct":
            return "{ " + ", ".join(m.ir() for m in self.members) + " }"
        fail("no type for " + self.kind)

    def msl(self):
        if self.kind == "vector":
            return self.elem.msl() + str(self.count)
        if self.kind == "int":
            return "int" if self.signed else "uint"
        return self.kind

    def align(self):
        if self.kind == "vector":
            return 16 if self.count > 2 else 8
        if self.kind in ("matrix", "array"):
            return self.elem.align()
        return 4

    def scalar(self):
        return self.elem if self.kind == "vector" else self

    def tail(self):
        """of an overloaded function's name"""
        base = "i32" if self.scalar().kind == "int" else "f32"
        return ("v%d" % self.count if self.kind == "vector" else "") + base


FLOAT, INT, BOOL = Type("float"), Type("int"), Type("bool")


def vec(elem, count):
    return Type("vector", elem, count)


# ---- pixels that are discarded -------------------------------------------

# Where an instruction has literals rather than ids: from this word on, or
# these words
LITERALS = {12: (2, 3), 61: 3, 62: 2, 79: 4, 81: 3, 82: 4, 98: (4,), 99: (3,),
            246: 0, 247: 0}
LITERALS.update({code: (4,) for code in range(87, 98)})
DERIVE = (87, 89, 91, 93, 105, 207, 208, 209)   # samples of an implicit level, ...


def uses(code, w):
    """the places in w of ids that are read"""
    which = LITERALS.get(code, ())
    first = 0 if code in (62, 99, 249, 250, 251, 254) else 2
    if code == 251:
        return [0]
    return [i for i in range(first, len(w))
            if (i < which if isinstance(which, int) else i not in which)]


def discards_go_on(code, fresh):
    """A pixel that is discarded goes on as if it had not been, where what
    comes after needs a derivative.

    A sample's level comes from the neighbours of a pixel, four at a time.
    A neighbour that was discarded and has returned never computes its
    coordinates, and what the level is then made of is anyone's guess: it
    shows at the edges of a texture's transparent texels. Metal lets a
    function go on after discard_fragment for this. OpKill ends the
    function, so here it becomes the call (instruction 4416, which SPIR-V
    has as OpDemoteToHelperInvocation) and a branch to where the selection it
    is in ends. Values that would now be missing on the way are zeroes."""
    if not any(c == 252 for c, w in code) or not any(c in DERIVE for c, w in code):
        return code
    # the blocks, in SPIR-V's order, where a block comes after what dominates it
    start  = next(i for i, (c, w) in enumerate(code) if c == 248)
    end    = next(i for i, (c, w) in enumerate(code) if c == 56)
    blocks, order = {}, []
    for c, w in code[start:end]:
        if c == 248:
            order.append(w[0])
            blocks[w[0]] = []
        blocks[order[-1]].append((c, list(w)))

    def after(b):
        c, w = blocks[b][-1]
        return {249: lambda: w[:1], 250: lambda: w[1:3],
                251: lambda: w[1:2] + w[3::2]}.get(c, lambda: [])()

    def dominators():
        before = {b: [] for b in order}
        for b in order:
            for n in after(b):
                before[n].append(b)
        dom = {b: set(order) for b in order}
        dom[order[0]] = {order[0]}
        moved = True
        while moved:
            moved = False
            for b in order[1:]:
                came = [dom[x] for x in before[b]]
                now  = (set.intersection(*came) if came else set()) | {b}
                moved |= now != dom[b]
                dom[b] = now
        return dom, before

    dom, before = dominators()
    merges = {b: i[1][0] for b in order for i in blocks[b] if i[0] in (246, 247)}

    def derives(b):
        """is a derivative taken from here on?"""
        seen, todo = {b}, [b]
        while todo:
            b = todo.pop()
            if any(c in DERIVE for c, w in blocks[b]):
                return True
            todo += [n for n in after(b) if n not in seen]
            seen.update(after(b))
        return False

    types  = {w[1]: w[0] for c, w in code if len(w) > 1 and c not in (
        5, 6, 14, 15, 16, 71, 72) and not 19 <= c <= 39 and c not in (62, 99, 246, 247, 249, 250, 251)}
    news   = []

    def new():
        news.append(fresh + len(news))
        return news[-1]
    extra, nulls = [], {}

    def null(kind):
        if kind not in nulls:
            nulls[kind] = new()
            extra.append((46, [kind, nulls[kind]]))
        return nulls[kind]

    changed = False
    for b in order:
        if blocks[b][-1][0] != 252:
            continue
        # the innermost selection it is in that goes on somewhere
        inside = [h for h in order if h in merges and h in dom[b] and h != b
                  and merges[h] not in dom[b] and blocks[merges[h]][-1][0] != 255]
        inside.sort(key=lambda h: len(dom[h]))
        if not inside or not derives(merges[inside[-1]]):
            continue
        merge = merges[inside[-1]]
        blocks[b][-1:] = [(4416, []), (249, [merge])]
        for c, w in blocks[merge]:
            if c == 245:
                w += [null(w[0]), b]
        changed = True
    if not changed:
        return code

    # Values that no longer dominate where they are read go through a variable
    dom, before = dominators()
    made = {w[1]: b for b in order for c, w in blocks[b]
            if c not in (62, 99, 246, 247, 248, 249, 250, 251, 252, 254, 255, 4416) and len(w) > 1}
    kept, pointers = {}, {}
    images = {w[0] for c, w in code if c in (25, 26, 27, 32)}
    for b in order:
        for c, w in blocks[b]:
            if c == 245:
                for i in range(2, len(w), 2):
                    if w[i] in made and made[w[i]] not in dom[w[i + 1]]:
                        kept.setdefault(w[i], None)
                continue
            for i in uses(c, w):
                if w[i] in made and made[w[i]] not in dom[b]:
                    if types[w[i]] in images:
                        continue           # (names a resource: nothing at run time)
                    kept.setdefault(w[i], None)
    for v in kept:
        kind = types[v]
        if kind not in pointers:
            pointers[kind] = new()
            extra.append((32, [pointers[kind], SC_FUNCTION, kind]))
        kept[v] = new()
    for b in order:
        out = []
        for c, w in blocks[b]:
            if c == 245:
                out.append((c, w))
                continue
            for i in uses(c, w):
                if w[i] in kept and made[w[i]] not in dom[b]:
                    again = new()
                    out.append((61, [types[w[i]], again, kept[w[i]]]))
                    w[i] = again
            out.append((c, w))
        blocks[b] = out
    for b in order:
        for c, w in blocks[b]:
            if c != 245:
                continue
            for i in range(2, len(w), 2):
                if w[i] in kept and made[w[i]] not in dom[w[i + 1]]:
                    again = new()
                    blocks[w[i + 1]].insert(-1, (61, [types[w[i]], again, kept[w[i]]]))
                    w[i] = again
    for b in order:
        phis = [x for x in blocks[b] if x[0] in (248, 245)]
        rest, out = [x for x in blocks[b] if x[0] not in (248, 245)], []
        out += [(62, [kept[w[1]], w[1]]) for c, w in phis if c == 245 and w[1] in kept]
        for c, w in rest:
            out.append((c, w))
            if c not in (62, 99) and len(w) > 1 and w[1] in kept and made.get(w[1]) == b:
                out.append((62, [kept[w[1]], w[1]]))
        blocks[b] = phis + out
    # (the variables and their zeroes first)
    entry = blocks[order[0]]
    entry[1:1] = [(59, [pointers[types[v]], kept[v], SC_FUNCTION]) for v in kept]
    at = next(i for i, (c, w) in enumerate(entry) if c not in (248, 59))
    entry[at:at] = [(62, [kept[v], null(types[v])]) for v in kept]
    return code[:start - 1] + extra + code[start - 1:start] + \
        [i for b in order for i in blocks[b]] + code[end:]


class Shader:
    """One entry point in LLVM IR."""

    def __init__(self, words, name, module, later=False):
        self.entry     = name
        self.source    = module
        self.decorate  = {}
        self.member    = {}      # (struct, member, decoration): value
        self.types     = {}
        self.values    = {}      # id: (type, text)
        self.constants = set()
        self.pointers  = {}
        self.variables = []      # (id, storage, type)
        self.globals   = []
        self.locals    = []
        self.rows      = {}      # of uniform buffers: (argument, row): value
        self.first     = []      # what comes before the body
        self.body      = []
        self.declares  = {}
        self.temps     = 0
        self.model     = None
        self.local     = (1, 1, 1)
        self.functions = 0
        self.stores    = False   # it writes to a buffer
        self.later     = later   # it is to be of Metal 2.0
        self.atomics   = False
        self.early     = False   # depth and stencil are tested before it
        self.sampled   = set()   # variables an instruction samples
        self.reads     = set()   # storage images read, and written
        self.writes    = set()
        self.code      = []
        at = 5
        if words[0] != 0x07230203:
            fail("not SPIR-V")
        while at < len(words):
            count = words[at] >> 16
            self.code.append((words[at] & 0xffff, words[at + 1:at + count]))
            at += count
        self.code = discards_go_on(self.code, words[3])
        self.scan()
        for code, w in self.code:
            self.instruction(code, w)
        # (what a fragment function does not read is none of its arguments)
        read = {w[2] for code, w in self.code if code in (61, 65, 66)}
        self.variables = [v for v in self.variables if v[0] in read
                          or v[1] != SC_INPUT or self.model != "fragment"]
        # (a phi can take a value made further down)
        self.body = [re.sub(r"@@(\d+)@@", lambda m: self.values[int(m.group(1))][1], b)
                     for b in self.body]

    def scan(self):
        """Tables: a local variable stored to once, from a constant, and only
        read after that. GLSL's constant arrays come as these."""
        consts, stores, bad = set(), {}, set()
        locs = set()
        for code, w in self.code:
            if code in (43, 44, 46):
                consts.add(w[1])
            elif code == 59 and w[2] == SC_FUNCTION:
                locs.add(w[1])
                if len(w) > 3:
                    stores[w[1]] = [w[3]]
            elif code == 62 and w[0] in locs:
                stores.setdefault(w[0], []).append(w[1])
        chains = {}
        for code, w in self.code:
            if code in (65, 66) and w[2] in locs:
                chains[w[1]] = w[2]
            elif code == 62 and w[0] in chains:
                bad.add(chains[w[0]])
        self.tables = {v: s[0] for v, s in stores.items()
                       if len(s) == 1 and s[0] in consts and v not in bad}

    # -- emitting --

    def emit(self, text):
        self.body.append("  " + text)

    def value(self, text):
        self.temps += 1
        name = "%%t%d" % self.temps
        self.emit("%s = %s" % (name, text))
        return name

    def call(self, function, result, args, attr="#1"):
        """args: (type, text)"""
        self.declares[function] = "declare %s @%s(%s) %s" % (
            result, function, ", ".join(a[0] for a in args), attr)
        text = "call %s @%s(%s) %s" % (result, function, ", ".join(
            "%s %s" % (a[0].replace(" nocapture", "").replace(" readonly", ""), a[1])
            for a in args), attr)
        if result == "void":
            self.emit(text)
            return None
        return self.value(text)

    def splat(self, kind, scalar):
        if kind.kind != "vector":
            return scalar
        one = self.value("insertelement %s undef, %s %s, i32 0"
                         % (kind.ir(), kind.elem.ir(), scalar))
        return self.value("shufflevector %s %s, %s undef, <%d x i32> "
                          "zeroinitializer"
                          % (kind.ir(), one, kind.ir(), kind.count))

    def op(self, name, kind, a, b):
        return self.value("%s %s %s, %s" % (name, kind.ir(), a, b))

    def element(self, kind, text, i):
        return self.value("extractelement %s %s, i32 %d" % (kind.ir(), text, i))

    def build(self, kind, parts):
        """a vector of its scalars"""
        whole = "undef"
        for i, part in enumerate(parts):
            whole = self.value("insertelement %s %s, %s %s, i32 %d" % (
                kind.ir(), whole, kind.elem.ir(), part, i))
        return whole

    def cast(self, kind, text, to):
        if kind.ir() == to.ir():
            return text
        return self.value("bitcast %s %s to %s" % (kind.ir(), text, to.ir()))

    def flags(self, kind):
        return "<%d x i1>" % kind.count if kind.kind == "vector" else "i1"

    def choose(self, test, kind, a, b, yes, no):
        """yes where a `test` b, else no"""
        which = self.value("%s %s %s, %s" % (test, kind.ir(), a, b))
        return self.value("select %s %s, %s %s, %s %s" % (
            self.flags(kind), which, kind.ir(), yes, kind.ir(), no))

    def lit(self, kind, value):
        text = floatstr(value) if kind.scalar().kind == "float" else str(value)
        if kind.kind == "vector":
            return "<" + ", ".join(["%s %s" % (kind.elem.ir(), text)] * kind.count) + ">"
        return text

    def math(self, name, kind, *args):
        return self.call("air.%s.%s" % (name, kind.tail()), kind.ir(),
                         tuple((kind.ir(), a) for a in args))

    # -- reading --

    def const(self, ident):
        return int(self.values[ident][1])

    def instruction(self, code, w):
        handler = getattr(self, "op_%d" % code, None)
        if handler:
            handler(w)
        elif code in BINARY:
            self.result(w, self.op(BINARY[code], self.types[w[0]], self.text(w[2]),
                                   self.text(w[3])))
        elif code in COMPARE:
            kind = self.values[w[2]][0]
            self.result(w, self.value("%s %s %s, %s" % (
                COMPARE[code], kind.ir(), self.text(w[2]), self.text(w[3]))))
        # Capability, Extension, ExtInstImport, MemoryModel, Source,
        # SourceExtension, String, Name, MemberName, FunctionEnd,
        # SelectionMerge, LoopMerge
        elif code not in (17, 10, 11, 14, 3, 4, 5, 6, 7, 56, 247, 246):
            fail("%s: SPIR-V instruction %d is not translated" % (self.source, code))

    def op_15(self, w):          # EntryPoint
        self.model = {0: "vertex", 4: "fragment", 5: "kernel"}[w[0]]

    def op_16(self, w):          # ExecutionMode
        if w[1] == 17:
            self.local = tuple(w[2:5])
        elif w[1] == 9:          # EarlyFragmentTests
            self.early = True
        elif w[1] != 7:          # OriginUpperLeft
            fail("%s: execution mode %d" % (self.source, w[1]))

    def op_71(self, w):          # Decorate
        self.decorate[w[0], w[1]] = w[2] if len(w) > 2 else True

    def op_72(self, w):          # MemberDecorate
        self.member[w[0], w[1], w[2]] = w[3] if len(w) > 3 else True

    def op_19(self, w):
        self.types[w[0]] = Type("void")

    def op_20(self, w):
        self.types[w[0]] = BOOL

    def op_21(self, w):
        self.types[w[0]] = Type("int", signed=bool(w[2]))

    def op_22(self, w):
        self.types[w[0]] = FLOAT

    def op_23(self, w):
        self.types[w[0]] = Type("vector", self.types[w[1]], w[2])

    def op_24(self, w):
        self.types[w[0]] = Type("matrix", self.types[w[1]], w[2])

    def op_25(self, w):          # Image: sampled type, dimension, depth,
        self.types[w[0]] = Type("image", self.types[w[1]],      # arrayed, ms, sampled
                                image=(w[2], w[5], w[6]))
        if w[4] or w[2] not in (1, 2, 5):
            fail("%s: an image of an unknown kind" % self.source)
        if w[5] and w[6] == 2:
            raise Unsupported("it stores to a multisampled image")

    def op_27(self, w):
        self.types[w[0]] = self.types[w[1]]

    def op_28(self, w):
        self.types[w[0]] = Type("array", self.types[w[1]], self.const(w[2]), w[0])

    def op_29(self, w):          # RuntimeArray
        self.types[w[0]] = Type("array", self.types[w[1]], 0, w[0])

    def op_30(self, w):
        self.types[w[0]] = Type("struct", None, len(w) - 1, w[0],
                                [self.types[t] for t in w[1:]])

    def op_32(self, w):
        self.types[w[0]] = Type("pointer", self.types[w[2]], w[1])

    def op_33(self, w):
        self.types[w[0]] = Type("function")

    def op_1(self, w):           # Undef
        self.values[w[1]] = (self.types[w[0]], "undef")

    def op_41(self, w):
        self.values[w[1]] = (BOOL, "true")

    def op_42(self, w):
        self.values[w[1]] = (BOOL, "false")

    def op_43(self, w):          # Constant
        kind = self.types[w[0]]
        if kind.kind == "int":
            text = str(w[2] - (1 << 32) if w[2] >> 31 else w[2])
        else:
            text = floatbits(w[2])
        self.values[w[1]] = (kind, text)

    def op_44(self, w):          # ConstantComposite
        kind  = self.types[w[0]]
        parts = ", ".join("%s %s" % (self.values[v][0].ir(), self.values[v][1])
                          for v in w[2:])
        self.values[w[1]] = (kind, {"vector": "<%s>", "struct": "{ %s }"}.get(
            kind.kind, "[%s]") % parts)

    def op_46(self, w):          # ConstantNull
        kind = self.types[w[0]]
        self.values[w[1]] = (kind, {"int": "0", "bool": "false",
            "float": floatstr(0.0)}.get(kind.kind, "zeroinitializer"))

    # -- variables: each is memory, which LLVM then does away with --

    def op_54(self, w):          # Function
        self.functions += 1
        if self.functions > 1:
            fail(self.source + ": more than one function: inline the SPIR-V first")

    def op_59(self, w):          # Variable
        kind    = self.types[w[0]].elem
        ident   = w[1]
        storage = w[2]
        if storage == SC_FUNCTION:
            if ident in self.tables:
                self.globals.append(
                    "@table%d = internal unnamed_addr addrspace(2) constant %s %s, align 16"
                    % (ident, kind.ir(), self.values[self.tables[ident]][1]))
                self.pointers[ident] = ("slot", kind, "@table%d" % ident, " addrspace(2)")
                return
            self.locals.append("  %%v%d = alloca %s, align 16" % (ident, kind.ir()))
            self.pointers[ident] = ("slot", kind, "%%v%d" % ident, "")
            return
        if storage == SC_WORKGROUP:
            self.globals.append("@shared%d = internal addrspace(3) global %s undef, align 16"
                                % (ident, kind.ir()))
            self.pointers[ident] = ("slot", kind, "@shared%d" % ident, " addrspace(3)")
            return
        self.variables.append((ident, storage, kind))
        if storage == SC_OUTPUT and kind.kind == "struct":
            self.pointers[ident] = ("block", kind, ident, "")
        elif storage == SC_OUTPUT:
            self.pointers[ident] = ("slot", kind, "%%out%d" % ident, "")
        elif storage == SC_INPUT:
            self.pointers[ident] = ("slot", kind, "%%in%d" % ident, "")
        elif storage == SC_UNIFORM_CONSTANT:
            self.pointers[ident] = ("image", kind, ident, "")
        elif storage in (SC_UNIFORM, SC_PUSH):
            stored = bool(self.decorate.get((kind.ident, 3)))   # BufferBlock
            self.pointers[ident] = ("memory", kind, "%%arg%d" % ident,
                                    (stored, 0, (), 0))
        else:
            fail("%s: storage class %d" % (self.source, storage))

    def op_65(self, w):          # AccessChain
        kind = self.types[w[0]].elem
        base = self.pointers[w[2]]
        if base[0] == "block":
            which = self.const(w[3])
            if self.member.get((base[1].ident, which, 11)) != 0 or len(w) > 4:
                fail(self.source + ": a built-in output other than the position")
            self.pointers[w[1]] = ("slot", kind, "%%out%d" % base[2], "")
        elif base[0] == "slot":
            place = self.value("getelementptr inbounds %s%s* %s, i32 0, %s" % (
                base[1].ir(), base[3], base[2],
                ", ".join("i32 " + self.text(i) for i in w[3:])))
            self.pointers[w[1]] = ("slot", kind, place, base[3])
        elif base[0] == "memory":
            stored, offset, indices, stride = base[3]
            at = base[1]
            for i in w[3:]:
                if at.kind == "struct":
                    m       = self.const(i)
                    offset += self.member[at.ident, m, 35]
                    stride  = self.member.get((at.ident, m, 7), 0)
                    if (at.ident, m, 4) in self.member:
                        fail(self.source + ": a row major matrix")
                    at      = at.members[m]
                    continue
                step = self.decorate[at.ident, 6] if at.kind == "array" \
                    else stride if at.kind == "matrix" else 4
                if re.match(r"-?\d+$", self.text(i)):
                    offset += self.const(i) * step
                else:
                    indices += ((self.text(i), step),)
                at = at.elem
            self.pointers[w[1]] = ("memory", at, base[2],
                                   (stored, offset, indices, stride))
        else:
            fail(self.source + ": an access chain into " + base[0])

    op_66 = op_65

    def memory_word(self, indices, offset, shift):
        """The number of the 16 byte row, or of the word, at an offset"""
        where = None
        for text, step in indices:
            if step % (1 << shift):
                return None
            part  = self.op("mul", INT, text, str(step >> shift)) \
                if step >> shift != 1 else text
            where = part if where is None else self.op("add", INT, where, part)
        if where is None:
            return str(offset >> shift)
        return self.op("add", INT, where, str(offset >> shift)) if offset >> shift \
            else where

    def row(self, name, where):
        """A row of a uniform buffer. One whose place is known is read once,
        at the start."""
        text = ("%s = getelementptr inbounds <4 x float> addrspace(2)* %s, i32 %s",
                "%s = load <4 x float> addrspace(2)* %s, align 16")
        if re.match(r"\d+$", where):
            if (name, where) not in self.rows:
                at = "%%row%d" % len(self.rows)
                self.rows[name, where] = at
                self.first += ["  " + text[0] % (at + "p", name, where),
                               "  " + text[1] % (at, at + "p")]
            return self.rows[name, where]
        place = self.value((text[0] % ("", name, where))[3:])
        return self.value((text[1] % ("", place))[3:])

    def memory_load(self, kind, name, place):
        stored, offset, indices, stride = place
        if kind.kind in ("matrix", "array", "struct"):
            whole = "undef"
            for i in range(kind.count):
                if kind.kind == "struct":
                    part  = kind.members[i]
                    step  = self.member[kind.ident, i, 35]
                    inner = self.member.get((kind.ident, i, 7), 0)
                else:
                    part  = kind.elem
                    step  = i * (stride if kind.kind == "matrix"
                                 else self.decorate[kind.ident, 6])
                    inner = stride
                text  = self.memory_load(part, name,
                                         (stored, offset + step, indices, inner))
                whole = self.value("insertvalue %s %s, %s %s, %d" % (
                    kind.ir(), whole, part.ir(), text, i))
            return whole
        if stored:
            if kind.kind == "vector":
                fail(self.source + ": a vector in a storage buffer")
            where = self.memory_word(indices, offset, 2)
            place = self.value("getelementptr inbounds i32 addrspace(1)* %s, i32 %s"
                               % (name, where))
            return self.cast(INT, self.value(
                "load i32 addrspace(1)* %s, align 4" % place), kind)
        row = vec(FLOAT, 4)
        where = self.memory_word(indices, offset, 4)
        if where is None:
            fail(self.source + ": an array in a uniform buffer of less than 16 bytes an element")
        text  = self.row(name, where)
        count = kind.count if kind.kind == "vector" else 1
        first = (offset >> 2) & 3
        if first + count > 4 or offset & 3:
            fail(self.source + ": a value across two rows of a uniform buffer")
        base = kind.scalar()
        if base.kind == "int":
            text = self.cast(row, text, vec(base, 4))
            row  = vec(base, 4)
        if kind.kind != "vector":
            return self.element(row, text, first)
        if count == 4:
            return text
        return self.value("shufflevector %s %s, %s undef, <%d x i32> <%s>" % (
            row.ir(), text, row.ir(), count,
            ", ".join("i32 %d" % (first + i) for i in range(count))))

    def op_61(self, w):          # Load
        kind    = self.types[w[0]]
        pointer = self.pointers[w[2]]
        if pointer[0] == "image":
            self.pointers[w[1]] = pointer
        elif pointer[0] == "slot":
            self.values[w[1]] = (kind, self.value("load %s%s* %s, align %d" % (
                kind.ir(), pointer[3], pointer[2], kind.align())))
        else:
            self.values[w[1]] = (kind, self.memory_load(kind, pointer[2], pointer[3]))

    def op_62(self, w):          # Store
        if w[0] in self.tables:
            return
        pointer    = self.pointers[w[0]]
        kind, text = self.values[w[1]]
        if pointer[0] == "memory" and pointer[3][0] and kind.kind in ("int", "float"):
            where = self.memory_word(pointer[3][2], pointer[3][1], 2)
            place = self.value("getelementptr inbounds i32 addrspace(1)* %s, i32 %s"
                               % (pointer[2], where))
            self.emit("store i32 %s, i32 addrspace(1)* %s, align 4"
                      % (self.cast(kind, text, INT), place))
            return
        if pointer[0] != "slot":
            fail(self.source + ": a store to " + pointer[0])
        self.emit("store %s %s, %s%s* %s, align %d" % (
            kind.ir(), text, kind.ir(), pointer[3], pointer[2], kind.align()))

    def access(self, may):
        """What each call that samples, reads or writes a texture ends with
        from Metal 2.0 on: what may be done with that texture, 0 to sample it,
        1 to read it, 2 to write it"""
        return (("i32", str(may)),) if self.later else ()

    def atomic(self, w, name):
        """On a word of a storage buffer, relaxed, as Vulkan's are. The two
        after the value are the order and the scope, the device's."""
        self.atomics = True
        pointer = self.pointers[w[2]]
        if pointer[0] == "slot" and "(3)" in pointer[3] and self.types[w[0]].kind == "int":
            # (of the memory a workgroup shares: the scope is the workgroup's)
            self.result(w, self.call("air.atomic.local." + name, "i32", (
                ("i32 addrspace(3)* nocapture", pointer[2]), ("i32", self.text(w[5])),
                ("i32", "0"), ("i32", "1"), ("i1", "true")), "#5"))
            return
        if pointer[0] != "memory" or not pointer[3][0] or self.types[w[0]].kind != "int":
            fail(self.source + ": an atomic on other than a word of a storage buffer or of shared memory")
        where = self.memory_word(pointer[3][2], pointer[3][1], 2)
        place = self.value("getelementptr inbounds i32 addrspace(1)* %s, i32 %s"
                           % (pointer[2], where))
        self.result(w, self.call("air.atomic.global." + name, "i32", (
            ("i32 addrspace(1)* nocapture", place), ("i32", self.text(w[5])),
            ("i32", "0"), ("i32", "2"), ("i1", "true")), "#5"))

    def op_229(self, w):         # AtomicExchange
        self.atomic(w, "xchg.i32")

    def op_234(self, w):         # AtomicIAdd
        self.atomic(w, "add.u.i32")

    def op_239(self, w):         # AtomicUMax
        self.atomic(w, "max.u.i32")

    def op_240(self, w):         # AtomicAnd
        self.atomic(w, "and.u.i32")

    def op_241(self, w):         # AtomicOr
        self.atomic(w, "or.u.i32")

    def op_242(self, w):         # AtomicXor
        self.atomic(w, "xor.u.i32")

    # -- values --

    def result(self, w, text):
        self.values[w[1]] = (self.types[w[0]], text)

    def text(self, ident):
        return self.values[ident][1]

    def convert(self, w, name):
        kind = self.values[w[2]][0]
        self.result(w, self.value("%s %s %s to %s" % (
            name, kind.ir(), self.text(w[2]), self.types[w[0]].ir())))

    def op_109(self, w):         # ConvertFToU
        self.convert(w, "fptoui")

    def op_110(self, w):         # ConvertFToS
        self.convert(w, "fptosi")

    def op_111(self, w):         # ConvertSToF
        self.convert(w, "sitofp")

    def op_112(self, w):         # ConvertUToF
        self.convert(w, "uitofp")

    def op_124(self, w):         # Bitcast
        self.result(w, self.cast(self.values[w[2]][0], self.text(w[2]), self.types[w[0]]))

    def op_126(self, w):         # SNegate
        kind = self.types[w[0]]
        self.result(w, self.op("sub", kind, self.lit(kind, 0), self.text(w[2])))

    def negated(self, kind, text):
        return self.op("fsub", kind, self.lit(kind, -0.0), text)

    def op_127(self, w):         # FNegate
        self.result(w, self.negated(self.types[w[0]], self.text(w[2])))

    def op_200(self, w):         # Not
        kind = self.types[w[0]]
        self.result(w, self.op("xor", kind, self.text(w[2]), self.lit(kind, -1)))

    def op_201(self, w):         # BitFieldInsert, of a place that is known
        kind = self.types[w[0]]
        at, bits = self.const(w[4]), self.const(w[5])
        mask = ((1 << bits) - 1) << at
        rest = self.op("and", kind, self.text(w[2]), self.lit(kind, ~mask & 0xffffffff))
        part = self.op("shl", kind, self.text(w[3]), self.lit(kind, at))
        part = self.op("and", kind, part, self.lit(kind, mask))
        self.result(w, self.op("or", kind, rest, part))

    def op_168(self, w):         # LogicalNot
        kind = self.types[w[0]]
        ones = "true" if kind.kind == "bool" else \
            "<" + ", ".join(["i1 true"] * kind.count) + ">"
        self.result(w, self.op("xor", kind, self.text(w[2]), ones))

    def mod(self, kind, a, b):
        """x - y * floor(x / y)"""
        whole = self.math("floor", kind, self.op("fdiv", kind, a, b))
        return self.op("fsub", kind, a, self.op("fmul", kind, b, whole))

    def op_141(self, w):         # FMod
        self.result(w, self.mod(self.types[w[0]], self.text(w[2]), self.text(w[3])))

    def op_142(self, w):         # VectorTimesScalar
        kind = self.types[w[0]]
        self.result(w, self.op("fmul", kind, self.text(w[2]),
                               self.splat(kind, self.text(w[3]))))

    def matrix_vector(self, mkind, matrix, vkind, vector):
        kind, total = mkind.elem, None
        for i in range(mkind.count):
            column = self.value("extractvalue %s %s, %d" % (mkind.ir(), matrix, i))
            scale  = self.splat(kind, self.element(vkind, vector, i))
            part   = self.op("fmul", kind, column, scale)
            total  = part if total is None else self.op("fadd", kind, total, part)
        return total

    def op_145(self, w):         # MatrixTimesVector
        mkind, matrix = self.values[w[2]]
        self.result(w, self.matrix_vector(mkind, matrix, *self.values[w[3]]))

    def op_146(self, w):         # MatrixTimesMatrix
        akind, a = self.values[w[2]]
        bkind, b = self.values[w[3]]
        kind, whole = self.types[w[0]], "undef"
        for i in range(bkind.count):
            column = self.value("extractvalue %s %s, %d" % (bkind.ir(), b, i))
            whole  = self.value("insertvalue %s %s, %s %s, %d" % (
                kind.ir(), whole, kind.elem.ir(),
                self.matrix_vector(akind, a, bkind.elem, column), i))
        self.result(w, whole)

    def dot(self, kind, a, b):
        product, total = self.op("fmul", kind, a, b), None
        for i in range(kind.count):
            part  = self.element(kind, product, i)
            total = part if total is None else self.op("fadd", FLOAT, total, part)
        return total

    def op_148(self, w):         # Dot
        self.result(w, self.dot(self.values[w[2]][0], self.text(w[2]), self.text(w[3])))

    def reduced(self, w, name):
        kind, text = self.values[w[2]]
        total = None
        for i in range(kind.count):
            part  = self.element(kind, text, i)
            total = part if total is None else self.op(name, BOOL, total, part)
        self.result(w, total)

    def op_154(self, w):         # Any
        self.reduced(w, "or")

    def op_155(self, w):         # All
        self.reduced(w, "and")

    def op_156(self, w):         # IsNan: by its bits, which no optimiser doubts
        kind = self.values[w[2]][0]
        bits = Type("vector", INT, kind.count) if kind.kind == "vector" else INT
        text = self.op("and", bits, self.cast(kind, self.text(w[2]), bits),
                       self.lit(bits, 0x7fffffff))
        self.result(w, self.value("icmp ugt %s %s, %s" % (
            bits.ir(), text, self.lit(bits, 0x7f800000))))

    def op_169(self, w):         # Select
        kind  = self.types[w[0]]
        ckind = self.values[w[2]][0]
        self.result(w, self.value("select %s %s, %s %s, %s %s" % (
            ckind.ir(), self.text(w[2]), kind.ir(), self.text(w[3]), kind.ir(),
            self.text(w[4]))))

    def op_79(self, w):          # VectorShuffle
        a, b = self.values[w[2]], self.values[w[3]]
        first, second = a[1], b[1]
        kind, picks = a[0], list(w[4:])
        if a[0].count != b[0].count:
            # LLVM wants two of a size: the smaller one is made as large
            kind = a[0] if a[0].count > b[0].count else b[0]
            def grown(v):
                if v[0].count == kind.count:
                    return v[1]
                return self.value("shufflevector %s %s, %s undef, <%d x i32> <%s>" % (
                    v[0].ir(), v[1], v[0].ir(), kind.count, ", ".join(
                        "i32 %d" % i if i < v[0].count else "i32 undef"
                        for i in range(kind.count))))
            first, second = grown(a), grown(b)
            picks = [p if p == 0xffffffff or p < a[0].count
                     else p - a[0].count + kind.count for p in picks]
        self.result(w, self.value("shufflevector %s %s, %s %s, <%d x i32> <%s>" % (
            kind.ir(), first, kind.ir(), second, len(picks),
            ", ".join("i32 undef" if p == 0xffffffff else "i32 %d" % p for p in picks))))

    def op_80(self, w):          # CompositeConstruct
        kind  = self.types[w[0]]
        if kind.kind == "vector":
            parts = []
            for part in w[2:]:
                pkind, text = self.values[part]
                parts += [self.element(pkind, text, i) for i in range(pkind.count)] \
                    if pkind.kind == "vector" else [text]
            self.result(w, self.build(kind, parts))
            return
        whole = "undef"
        for i, part in enumerate(w[2:]):
            whole = self.value("insertvalue %s %s, %s %s, %d" % (
                kind.ir(), whole, self.values[part][0].ir(), self.text(part), i))
        self.result(w, whole)

    def op_81(self, w):          # CompositeExtract
        kind, text = self.values[w[2]]
        for i in w[3:]:
            if kind.kind == "vector":
                text = self.element(kind, text, i)
                kind = kind.elem
            else:
                text = self.value("extractvalue %s %s, %d" % (kind.ir(), text, i))
                kind = kind.members[i] if kind.kind == "struct" else kind.elem
        self.result(w, text)

    def op_82(self, w):          # CompositeInsert
        okind, part = self.values[w[2]]
        kind, whole = self.values[w[3]]
        path, kinds, wholes = w[4:], [kind], [whole]
        for i in path[:-1]:
            wholes.append(self.value("extractvalue %s %s, %d" % (kinds[-1].ir(), wholes[-1], i)))
            kinds.append(kinds[-1].members[i] if kinds[-1].kind == "struct" else kinds[-1].elem)
        for i, k, text in zip(reversed(path), reversed(kinds), reversed(wholes)):
            part = self.value("insert%s %s %s, %s %s, %s%d" % (
                "element" if k.kind == "vector" else "value", k.ir(), text, okind.ir(),
                part, "i32 " if k.kind == "vector" else "", i))
            okind = k
        self.result(w, part)

    def op_83(self, w):          # CopyObject
        self.result(w, self.text(w[2]))

    # -- images --

    def image(self, ident, use):
        """(the variable, its type, the argument's type and name)"""
        pointer = self.pointers[ident]
        kind    = pointer[1]
        dim, ms, storage = kind.image
        if use in ("read", "write"):
            (self.reads if use == "read" else self.writes).add(pointer[2])
        elif use == "sample":
            self.sampled.add(pointer[2])
        shape = "texture_3d" if dim == 2 else "texture_2d_ms" if ms else "texture_2d"
        return pointer[2], kind, shape, "%struct._" + shape + "_t addrspace(1)*", \
            "%%%s%d" % ("read" if use == "read" else "arg", pointer[2])

    def texel(self, kind):
        """(type, how a function's name ends)"""
        if kind.elem.kind == "float":
            return "<4 x float>", "v4f32"
        return "<4 x i32>", ("s" if kind.elem.signed else "u") + ".v4i32"

    def sample(self, w, level, offset=None, bias=None):
        ident, kind, shape, tkind, name = self.image(w[2], "sample")
        count  = 3 if shape == "texture_3d" else 2
        result, tail = self.texel(kind)
        # (the last is the level, or with "false" before it what is added
        # to the level the derivatives give)
        self.result(w, self.call("air.sample_%s.%s" % (shape, tail), result, (
            (tkind + " nocapture readonly", name),
            ("%struct._sampler_t addrspace(2)* nocapture readonly", "%%samp%d" % ident),
            ("<%d x float>" % count, self.text(w[3])),
            ("i1", "true" if offset else "false"),
            ("<%d x i32>" % count, offset or "zeroinitializer"),
            ("i1", "true" if level else "false"),
            ("float", level or bias or floatstr(0.0))) + self.access(0), "#2"))

    def op_87(self, w):          # ImageSampleImplicitLod
        if self.model != "fragment":
            fail(self.source + ": a sample with no level outside a fragment function")
        if len(w) > 4 and w[4] != 1:
            fail(self.source + ": a sample with operands other than a bias")
        self.sample(w, None, bias=self.text(w[5]) if len(w) > 4 else None)

    def derivative(self, w, name):
        if self.model != "fragment" or self.types[w[0]].ir() != "<2 x float>":
            fail(self.source + ": a derivative of other than two floats")
        self.result(w, self.call("air.%s.v2f32" % name, "<2 x float>",
                                 (("<2 x float>", self.text(w[2])),), "#2"))

    def op_207(self, w):         # DPdx
        self.derivative(w, "dfdx")

    def op_208(self, w):         # DPdy
        self.derivative(w, "dfdy")

    def op_88(self, w):          # ImageSampleExplicitLod
        if w[4] == 2:
            self.sample(w, self.text(w[5]))
        elif w[4] == 2 | 8:      # Lod | ConstOffset
            self.sample(w, self.text(w[5]), self.text(w[6]))
        else:
            fail(self.source + ": a sample with other than a level and an offset")

    def op_100(self, w):         # Image: of a sampled one
        self.pointers[w[1]] = self.pointers[w[2]]

    def fetch(self, w, use):
        ident, kind, shape, tkind, name = self.image(w[2], use)
        dim, ms, storage = kind.image
        operands = w[4] if len(w) > 4 else 0
        if operands not in (0, 2, 64):
            fail(self.source + ": a fetch with operands")
        if dim == 5:
            # A texel buffer: 16 bit words in memory
            place = self.value("getelementptr inbounds i16 addrspace(1)* %s, i32 %s"
                               % (name, self.text(w[3])))
            text  = self.value("load i16 addrspace(1)* %s, align 2" % place)
            text  = self.value("zext i16 %s to i32" % text)
            self.result(w, self.value("insertelement <4 x i32> <i32 0, i32 0, i32 0, "
                                      "i32 1>, i32 %s, i32 0" % text))
            return
        result, tail = self.texel(kind)
        last = self.text(w[5]) if operands else "0"
        self.result(w, self.call("air.read_%s.%s" % (shape, tail), result, (
            (tkind + " nocapture readonly", name),
            (self.values[w[3]][0].ir(), self.text(w[3])), ("i32", last))
            + self.access(1 if use == "read" or ms else 0), "#2"))

    def op_95(self, w):          # ImageFetch
        self.fetch(w, "fetch")

    def op_98(self, w):          # ImageRead
        self.fetch(w, "read")

    def op_99(self, w):          # ImageWrite
        ident, kind, shape, tkind, name = self.image(w[0], "write")
        if len(w) > 3:
            fail(self.source + ": an image write with operands")
        result, tail = self.texel(kind)
        self.call("air.write_%s.%s" % (shape, tail), "void", (
            (tkind + " nocapture", name),
            (self.values[w[1]][0].ir(), self.text(w[1])),
            (result, self.text(w[2])), ("i32", "0")) + self.access(2), "#3")

    def image_size(self, ident, level, use="fetch"):
        var, kind, shape, tkind, name = self.image(ident, use)
        parts = []
        for side in ("width", "height", "depth")[:3 if shape == "texture_3d" else 2]:
            args = ((tkind + " nocapture readonly", name),)
            if shape != "texture_2d_ms":
                args += (("i32", level),)
            parts.append(self.call("air.get_%s_%s" % (side, shape), "i32", args, "#4"))
        return parts

    def op_103(self, w):         # ImageQuerySizeLod
        self.result(w, self.build(self.types[w[0]], self.image_size(w[2], self.text(w[3]))))

    def op_104(self, w):         # ImageQuerySize
        # (a storage image that is also read: of what it writes to)
        ident = self.pointers[w[2]][2]
        self.sizes_of = getattr(self, "sizes_of", set()) | {ident}
        self.result(w, self.build(self.types[w[0]], self.image_size(w[2], "0")))

    def op_107(self, w):         # ImageQuerySamples
        var, kind, shape, tkind, name = self.image(w[2], "fetch")
        self.result(w, self.call("air.get_num_samples_" + shape, "i32",
                                 ((tkind + " nocapture readonly", name),), "#4"))

    def op_105(self, w):         # ImageQueryLod
        # Metal has this from 2.2 on: made of the derivatives, as the larger
        # of the two footprints in texels
        width, height = self.image_size(w[2], "0")
        kind = vec(FLOAT, 2)
        size = self.build(kind, [self.value("uitofp i32 %s to float" % s)
                                 for s in (width, height)])
        long = []
        for name in ("air.dfdx.v2f32", "air.dfdy.v2f32"):
            d = self.call(name, kind.ir(), ((kind.ir(), self.text(w[3])),), "#2")
            d = self.op("fmul", kind, d, size)
            long.append(self.dot(kind, d, d))
        rho = self.math("fmax", FLOAT, *long)
        lod = self.op("fmul", FLOAT, self.math("log2", FLOAT, rho), floatstr(0.5))
        self.result(w, self.build(kind, [self.math("fmax", FLOAT, lod, floatstr(0.0)), lod]))

    # -- the extended instructions --

    def saturate(self, kind, text):
        return self.math("fmin", kind, self.math("fmax", kind, text, self.lit(kind, 0.0)),
                         self.lit(kind, 1.0))

    def inverse(self, kind, text):
        """of a 3 by 3 matrix: its adjugate over its determinant"""
        if kind.count != 3 or kind.elem.count != 3:
            fail(self.source + ": the inverse of a matrix of another size than 3")
        m = []
        for i in range(3):
            column = self.value("extractvalue %s %s, %d" % (kind.ir(), text, i))
            m.append([self.element(kind.elem, column, j) for j in range(3)])
        def minor(a, b, c, d):
            return self.op("fsub", FLOAT, self.op("fmul", FLOAT, a, b),
                           self.op("fmul", FLOAT, c, d))
        adj = [[None] * 3 for i in range(3)]
        for i in range(3):
            for j in range(3):
                a, b = [k for k in range(3) if k != j], [k for k in range(3) if k != i]
                text_ = minor(m[a[0]][b[0]], m[a[1]][b[1]], m[a[1]][b[0]], m[a[0]][b[1]])
                adj[i][j] = self.negated(FLOAT, text_) if (i + j) & 1 else text_
        det = None
        for i in range(3):
            part = self.op("fmul", FLOAT, m[i][0], adj[0][i])
            det  = part if det is None else self.op("fadd", FLOAT, det, part)
        whole = "undef"
        for i in range(3):
            column = self.build(kind.elem, [self.op("fdiv", FLOAT, adj[j][i], det)
                                            for j in range(3)])
            whole = self.value("insertvalue %s %s, %s %s, %d" % (
                kind.ir(), whole, kind.elem.ir(), column, i))
        return whole

    def op_12(self, w):          # ExtInst
        kind = self.types[w[0]]
        code = w[3]
        args = [self.text(v) for v in w[4:]]
        # Round (to even, as Vulkan's drivers do), RoundEven, Trunc, Floor,
        # Ceil, Sin, Cos, Atan2, Pow, Exp, Log, Exp2, Log2, Sqrt, FMin, FMax
        same = {1: "rint", 2: "rint", 3: "trunc", 8: "floor", 9: "ceil",
                13: "sin", 14: "cos", 25: "atan2", 26: "pow", 27: "exp",
                28: "log", 29: "exp2", 30: "log2", 31: "sqrt",
                37: "fmin", 40: "fmax"}
        # UMin, SMin, UMax, SMax
        whole = {38: "ult", 39: "slt", 41: "ugt", 42: "sgt"}
        if code in same:
            text = self.math(same[code], kind, *args)
        elif code in whole:
            text = self.choose("icmp " + whole[code], kind, args[0], args[1], *args)
        elif code == 4:          # FAbs
            bits = vec(INT, kind.count) if kind.kind == "vector" else INT
            text = self.cast(bits, self.op("and", bits, self.cast(kind, args[0], bits),
                                           self.lit(bits, 0x7fffffff)), kind)
        elif code == 5:          # SAbs
            text = self.choose("icmp slt", kind, args[0], self.lit(kind, 0),
                               self.op("sub", kind, self.lit(kind, 0), args[0]), args[0])
        elif code == 6:          # FSign
            text = self.choose("fcmp ogt", kind, args[0], self.lit(kind, 0.0),
                               self.lit(kind, 1.0), args[0])
            text = self.choose("fcmp olt", kind, args[0], self.lit(kind, 0.0),
                               self.lit(kind, -1.0), text)
        elif code == 10:         # Fract
            text = self.op("fsub", kind, args[0], self.math("floor", kind, args[0]))
        elif code == 11:         # Radians
            text = self.op("fmul", kind, args[0], self.lit(kind, 0.017453292519943295))
        elif code == 12:         # Degrees
            text = self.op("fmul", kind, args[0], self.lit(kind, 57.29577951308232))
        elif code == 34:         # MatrixInverse
            text = self.inverse(kind, args[0])
        elif code == 43:         # FClamp
            text = self.math("fmin", kind, self.math("fmax", kind, args[0], args[1]), args[2])
        elif code == 45:         # SClamp
            text = self.choose("icmp sgt", kind, args[0], args[1], args[0], args[1])
            text = self.choose("icmp slt", kind, text, args[2], text, args[2])
        elif code == 46:         # FMix
            rest = self.op("fsub", kind, self.lit(kind, 1.0), args[2])
            text = self.op("fadd", kind, self.op("fmul", kind, args[0], rest),
                           self.op("fmul", kind, args[1], args[2]))
        elif code == 48:         # Step
            text = self.choose("fcmp olt", kind, args[1], args[0],
                               self.lit(kind, 0.0), self.lit(kind, 1.0))
        elif code == 49:         # SmoothStep
            t    = self.op("fdiv", kind, self.op("fsub", kind, args[2], args[0]),
                           self.op("fsub", kind, args[1], args[0]))
            t    = self.saturate(kind, t)
            text = self.op("fsub", kind, self.lit(kind, 3.0),
                           self.op("fmul", kind, self.lit(kind, 2.0), t))
            text = self.op("fmul", kind, t, self.op("fmul", kind, t, text))
        elif code == 55:         # PackUnorm4x8
            parts = self.op("fmul", vec(FLOAT, 4), self.saturate(vec(FLOAT, 4), args[0]),
                            self.lit(vec(FLOAT, 4), 255.0))
            parts = self.value("fptoui <4 x float> %s to <4 x i32>" % self.math("rint", vec(FLOAT, 4), parts))
            text  = None
            for i in range(4):
                part = self.element(vec(INT, 4), parts, i)
                part = self.op("shl", INT, part, str(8 * i)) if i else part
                text = part if text is None else self.op("or", INT, text, part)
        elif code == 64:         # UnpackUnorm4x8
            text = "undef"
            for i in range(4):
                part = self.op("and", INT, self.op("lshr", INT, args[0], str(8 * i)), "255")
                part = self.op("fdiv", FLOAT, self.value("uitofp i32 %s to float" % part), floatstr(255.0))
                text = self.value("insertelement <4 x float> %s, float %s, i32 %d" % (text, part, i))
        elif code == 75:         # FindUMsb: the place of the top bit, halved to; -1 of 0
            rest, text = args[0], "0"
            for step in (16, 8, 4, 2, 1):
                large = self.value("icmp ugt i32 %s, %d" % (rest, (1 << step) - 1))
                rest  = self.value("select i1 %s, i32 %s, i32 %s" % (large, self.op("lshr", INT, rest, str(step)), rest))
                text  = self.value("select i1 %s, i32 %s, i32 %s" % (large, self.op("add", INT, text, str(step)), text))
            text = self.value("select i1 %s, i32 -1, i32 %s" % (self.value("icmp eq i32 %s, 0" % args[0]), text))
        elif code == 66:         # Length
            vkind = self.values[w[4]][0]
            text  = self.math("sqrt", FLOAT, self.dot(vkind, args[0], args[0]))
        else:
            fail("%s: extended instruction %d is not translated" % (self.source, code))
        self.result(w, text)

    # -- flow --

    def op_248(self, w):         # Label
        self.body.append("b%d:" % w[0])

    def op_249(self, w):         # Branch
        self.emit("br label %%b%d" % w[0])

    def op_250(self, w):         # BranchConditional
        self.emit("br i1 %s, label %%b%d, label %%b%d" % (self.text(w[0]), w[1], w[2]))

    def op_251(self, w):         # Switch
        self.emit("switch i32 %s, label %%b%d [%s]" % (self.text(w[0]), w[1], " ".join(
            "i32 %d, label %%b%d" % (w[i] - (1 << 32) if w[i] >> 31 else w[i], w[i + 1])
            for i in range(2, len(w), 2))))

    def op_245(self, w):         # Phi
        kind = self.types[w[0]]
        self.result(w, self.value("phi %s %s" % (kind.ir(), ", ".join(
            "[ @@%d@@, %%b%d ]" % (w[i], w[i + 1]) for i in range(2, len(w), 2)))))

    def op_252(self, w):         # Kill
        self.call("air.discard_fragment", "void", (), "#3")
        self.emit("br label %leave")

    def op_4416(self, w):        # DemoteToHelperInvocation: discards_go_on
        self.call("air.discard_fragment", "void", (), "#3")

    def op_253(self, w):         # Return
        self.emit("br label %leave")

    def op_255(self, w):         # Unreachable
        self.emit("unreachable")

    def op_224(self, w):         # ControlBarrier
        # (threadgroup and device memory; what a function writes to an image
        # it does not read again: the reads are of a copy)
        self.call("air.wg.barrier", "void", (("i32", "3"), ("i32", "1")), "#3")

    def op_225(self, w):         # MemoryBarrier: of images, see above
        pass

    # -- the module --

    def builtin(self, ident):
        return self.decorate.get((ident, 11))

    def arguments(self):
        """(IR type, name, metadata)"""
        args = []
        def location(v):
            return self.decorate.get((v[0], 30), 0)
        def sampled_at(ident):
            return "sample" if (ident, 17) in self.decorate else \
                "centroid" if (ident, 16) in self.decorate else "center"
        each = any(sampled_at(v[0]) == "sample" for v in self.variables if v[1] == SC_INPUT)
        for ident, storage, kind in sorted(self.variables, key=location):
            if storage != SC_INPUT:
                continue
            if self.builtin(ident) is not None:
                if self.builtin(ident) not in BUILTINS:
                    fail("%s: built-in input %d" % (self.source, self.builtin(ident)))
                info, tname = BUILTINS[self.builtin(ident)]
                if each:
                    info = info.replace('!"air.center"', '!"air.sample"')
            elif self.model == "vertex":
                info  = '!"air.vertex_input", !"air.location_index", i32 %d, i32 1' \
                    % self.decorate[ident, 30]
                tname = kind.msl()
            else:
                info  = '!"air.fragment_input", !"user(locn%d)", %s' % (
                    self.decorate[ident, 30], '!"air.flat"'
                    if (ident, 14) in self.decorate
                    else '!"air.%s", !"air.perspective"' % sampled_at(ident))
                tname = kind.msl()
            args.append((kind.ir(), "%%arg%d" % ident, info + ', !"air.arg_type_name", '
                '!"%s", !"air.arg_name", !"in%d"' % (tname, len(args))))
        textures, samplers, taken = [], [], set()
        for ident, storage, kind in sorted(self.variables, key=lambda v: (
                v[1] == SC_PUSH, self.decorate.get((v[0], 33), 0))):
            binding = self.decorate.get((ident, 33), 0)
            stored = storage == SC_UNIFORM and self.decorate.get((kind.ident, 3))
            if stored:
                slot = self.decorate.get((ident, 34), 0) + binding if self.model == "kernel" else 2 + binding
                if self.model == "vertex" or slot in taken:
                    fail(self.source + ": a storage buffer there is no place for")
                taken.add(slot)
                # (one that is only read says so of each of its members)
                written = any((kind.ident, i, 24) not in self.member for i in range(kind.count))
                self.stores |= written and self.model == "fragment"
                args.append((
                    "i32 addrspace(1)* nocapture" + ("" if written else " readonly"), "%%arg%d" % ident,
                    '!"air.buffer", !"air.location_index", i32 %d, i32 1, !"air.%s", '
                    '!"air.arg_type_size", i32 4, !"air.arg_type_align_size", i32 4, '
                    '!"air.arg_type_name", !"uint", !"air.arg_name", !"buffer%d"' % (
                        slot, "read_write" if written else "read", slot)))
            elif storage in (SC_UNIFORM, SC_PUSH):
                slot = 1 if storage == SC_PUSH or self.model == "vertex" else 0
                if storage == SC_UNIFORM and binding not in ((0,) if self.model == "vertex" else (1, 8)):
                    fail("%s: a uniform buffer at binding %d" % (self.source, binding))
                if slot in taken:
                    fail(self.source + ": a buffer there is no place for")
                taken.add(slot)
                args.append((
                    "<4 x float> addrspace(2)* nocapture readonly", "%%arg%d" % ident,
                    '!"air.buffer", !"air.location_index", i32 %d, i32 1, !"air.read", '
                    '!"air.arg_type_size", i32 16, !"air.arg_type_align_size", i32 16, '
                    '!"air.arg_type_name", !"float4", !"air.arg_name", !"buffer%d"' % (slot, slot)))
            elif storage == SC_UNIFORM_CONSTANT:
                dim, ms, access = kind.image
                if dim not in (1, 2) or access == 2 or kind.elem.kind != "float":
                    fail(self.source + ": a texture other than a sampled 2D or 3D one of floats")
                if ms:           # (its samples are read, by their number)
                    textures.append((
                        "%struct._texture_2d_ms_t addrspace(1)* nocapture readonly", "%%arg%d" % ident,
                        '!"air.texture", !"air.location_index", i32 %d, i32 1, '
                        '!"air.read", !"air.arg_type_name", !"texture2d_ms<float, read>", '
                        '!"air.arg_name", !"texture%d"' % (binding, binding)))
                    continue
                sides = dim + 1
                textures.append((
                    "%%struct._texture_%dd_t addrspace(1)* nocapture readonly" % sides, "%%arg%d" % ident,
                    '!"air.texture", !"air.location_index", i32 %d, i32 1, '
                    '!"air.sample", !"air.arg_type_name", !"texture%dd<float, sample>", '
                    '!"air.arg_name", !"texture%d"' % (binding, sides, binding)))
                if ident in self.sampled:
                    samplers.append((
                        "%struct._sampler_t addrspace(2)* nocapture readonly",
                        "%%samp%d" % ident,
                        '!"air.sampler", !"air.location_index", i32 %d, i32 1, '
                        '!"air.arg_type_name", !"sampler", !"air.arg_name", '
                        '!"sampler%d"' % (binding, binding)))
        return args + textures + samplers

    def outputs(self):
        """(type, id, metadata), the position first"""
        out = []
        for ident, storage, kind in self.variables:
            if storage != SC_OUTPUT:
                continue
            if kind.kind == "struct":
                kind = next(m for i, m in enumerate(kind.members)
                            if self.member.get((kind.ident, i, 11)) == 0)
                out.append((-1, kind, ident, '!"air.position", '
                    '!"air.arg_type_name", !"float4", !"air.arg_name", !"position"'))
                continue
            location = self.decorate[ident, 30]
            if self.model == "vertex":
                info = '!"air.vertex_output", !"user(locn%d)"' % location
            else:
                info = '!"air.render_target", i32 %d' % location + (", i32 0" if self.later else "")
            out.append((location, kind, ident, info + ', !"air.arg_type_name", !"%s"'
                        ', !"air.arg_name", !"out%d"' % (kind.msl(), location)))
        out = [o[1:] for o in sorted(out, key=lambda o: o[0])]
        if self.model == "fragment" and len(out) == 1:
            # a function that returns the colour itself: it has no name
            kind, ident, info = out[0]
            out = [(kind, ident, info[:info.index(', !"air.arg_name"')])]
        return out

    def attributes(self):
        """The vertex attributes: (name, location, type), for the container.
        The names are the arguments' own."""
        if self.model != "vertex":
            return []
        out = []
        found = sorted((v for v in self.variables if v[1] == SC_INPUT),
                       key=lambda v: self.decorate.get((v[0], 30), 0))
        for i, (ident, storage, kind) in enumerate(found):
            if self.builtin(ident) is None:
                out.append(("in%d" % i, self.decorate[ident, 30], DATA_TYPES[kind.msl()]))
        return out

    def module(self, target, triple, sdk):
        args  = self.arguments()
        if self.later:
            triple = LATER[target]
        elif self.stores:
            triple = WRITING[target]
        outs  = self.outputs()
        first = self.body.index(next(b for b in self.body if not b.startswith(" ")))
        plain = self.model == "fragment" and len(outs) == 1
        result = "void" if not outs else outs[0][0].ir() if plain \
            else "<{ " + ", ".join(o[0].ir() for o in outs) + " }>"
        opaque = sorted(set(re.findall(r"%struct\._\w+", " ".join(a[0] for a in args))))
        text  = ['target datalayout = "%s"' % LAYOUT,
                 'target triple = "%s"' % triple, ""]
        text += [o + " = type opaque" for o in opaque] + [""]
        text += self.globals
        text += ["define %s @%s(%s) #0 {" % (
                     result, self.entry, ", ".join("%s %s" % a[:2] for a in args))]
        text += [self.body[first]]
        text += self.locals
        text += ["  %%out%d = alloca %s, align 16" % (o[1], o[0].ir()) for o in outs]
        # (what a fragment function returns once it is discarded is nothing)
        if self.model == "fragment":
            text += ["  store %s zeroinitializer, %s* %%out%d, align %d" % (
                o[0].ir(), o[0].ir(), o[1], o[0].align()) for o in outs]
        for ident, storage, kind in self.variables:
            if storage == SC_INPUT:
                text += ["  %%in%d = alloca %s, align 16" % (ident, kind.ir()),
                         "  store %s %%arg%d, %s* %%in%d, align %d" % (
                             kind.ir(), ident, kind.ir(), ident, kind.align())]
        text += self.first
        text += self.body[first + 1:]
        text += ["leave:"]
        value = "undef"
        for i, o in enumerate(outs):
            loaded = "%%r%d" % i
            text.append("  %s = load %s* %%out%d, align %d"
                        % (loaded, o[0].ir(), o[1], o[0].align()))
            if self.model == "vertex" and "air.position" in o[2]:
                text += ["  %%y%d = extractelement <4 x float> %s, i32 1" % (i, loaded),
                         "  %%n%d = fsub float -0.0, %%y%d" % (i, i),
                         "  %%p%d = insertelement <4 x float> %s, float %%n%d, i32 1"
                         % (i, loaded, i)]
                loaded = "%%p%d" % i
            if not plain:
                text.append("  %%s%d = insertvalue %s %s, %s %s, %d" % (
                    i, result, value, o[0].ir(), loaded, i))
                value = "%%s%d" % i
        text += ["  ret " + (result if not outs else "%s %s" % (
                     result, "%r0" if plain else value)), "}", ""]
        text += sorted(self.declares.values())
        text += ["",
            "attributes #0 = { %snounwind %s }" % (
                "" if self.model == "vertex" else "noduplicate ", FUNCTION_ATTRS),
            "attributes #1 = { nounwind readnone }",
            "attributes #2 = { noduplicate nounwind readonly }",
            "attributes #3 = { noduplicate nounwind }",
            "attributes #4 = { nounwind readonly }"] + (
            ["attributes #5 = { nounwind }"] if self.stores or self.model == "kernel" else []) + ["",
            "!llvm.module.flags = !{!0, !1}",
            "!llvm.ident = !{!2}",
            "!air.version = !{!3}",
            "!air.language_version = !{!4}",
            "!air.compile_options = !{!5, !6, !7}",
            "!air.%s = !{!8}" % self.model,
            '!0 = !{i32 2, !"SDK Version", [2 x i32] [i32 %d, i32 %d]}' % sdk,
            '!1 = !{i32 1, !"wchar_size", i32 4}',
            '!2 = !{!"libretro parallel-dc gen_air.py"}',
            "!3 = !{i32 2, i32 0, i32 0}" if self.later else "!3 = !{i32 1, i32 8, i32 0}",
            '!4 = !{!"Metal", i32 %d, i32 %d, i32 0}' % ((2, 0) if self.later else (1, 2 if self.stores else 1)),
            '!5 = !{!"air.compile.denorms_disable"}',
            '!6 = !{!"air.compile.fast_math_disable"}',
            '!7 = !{!"air.compile.framebuffer_fetch_disable"}',
            "!8 = !{%s (%s)* @%s, !9, !10%s}" % (result, ", ".join(
                a[0].split("*")[0] + "*" if "*" in a[0] else a[0]
                for a in args), self.entry, ', !"early_fragment_tests"' if self.early else ""),
            "!9 = !{%s}" % ", ".join("!{%s}" % o[2] for o in outs),
            "!10 = !{%s}" % ", ".join("!{i32 %d, %s}" % (i, a[2])
                                      for i, a in enumerate(args)), ""]
        # Metadata had a type then: each string and node is marked, but not
        # what the numbered and the named ones themselves are
        for i, line in enumerate(text):
            if not line.startswith("!"):
                continue
            name, value = line.split(" = ", 1)
            if name[1:].isdigit():
                value = re.sub(r'!(?=["{0-9])', "metadata !", value)
            text[i] = name + " = " + value
        return "\n".join(text)


# ---- LLVM ----------------------------------------------------------------

PASSES = ("-sroa", "-instcombine", "-simplifycfg", "-gvn", "-instcombine",
          "-simplifycfg", "-globaldce", "-dce")


NAME = r'%(?:[-a-zA-Z$._][-a-zA-Z$._0-9]*|[0-9]+)'


def numbered(text):
    """The module with its function's values and blocks named by number, as
    LLVM counts them: the arguments, then each block and each value. (An
    opaque type keeps its name, which Metal goes by.)"""
    lines  = text.split("\n")
    start  = next(i for i, l in enumerate(lines) if l.startswith("define "))
    end    = next(i for i, l in enumerate(lines) if i > start and l == "}")
    names  = {}
    head   = lines[start]
    inside = head[head.index("(") + 1:head.rindex(")")]
    for arg in re.findall(NAME + r"(?=,|$)", inside):
        names[arg] = "%%%d" % len(names)
    body = []
    for i in range(start + 1, end):
        line  = re.sub(r"\s*; preds = .*$", "", lines[i])
        label = re.match(r"([-a-zA-Z$._0-9]+):", line) or \
            re.match(r"; <label>:([0-9]+)", line)
        if not line.strip():
            continue
        if i == start + 1 and not label:
            names["%entry number"] = "%%%d" % len(names)
        if label:
            names["%" + label.group(1)] = "%%%d" % len(names)
            continue
        made = re.match(r"\s+(%s) = " % NAME, line)
        if made:
            names[made.group(1)] = "%%%d" % len(names)
        body.append(line)
    def swap(line):
        return re.sub(r"%(?!struct\.)[-a-zA-Z$._0-9]+",
                      lambda m: names.get(m.group(0), m.group(0)), line)
    # (an argument with a number is one that is not named at all)
    head = re.sub(" " + NAME + r"(?=,|\))", "", head)
    return "\n".join(lines[:start] + [head] + [swap(l) for l in body]
                     + lines[end:])


def conversions(text, name):
    """An integer made a float, or a float an integer, is a call to a function
    of Metal's in the AIR of Apple's compiler, never LLVM's own instruction:
    air.convert.f.v2f32.u.v2i32. LLVM has its own until its passes have run,
    as it works out those of constants."""
    kinds    = {"sitofp": ("f", "s"), "uitofp": ("f", "u"),
                "fptosi": ("s", "f"), "fptoui": ("u", "f")}
    declares = {}
    def short(kind):
        m = re.match(r"(?:<(\d) x )?(float|i32)>?$", kind)
        if not m:
            fail("%s: a conversion of %s" % (name, kind))
        return ("v" + m.group(1) if m.group(1) else "") + ("f32" if m.group(2) == "float" else "i32")
    def call(m):
        to, of   = kinds[m.group(2)]
        function = "air.convert.%s.%s.%s.%s" % (to, short(m.group(5)), of, short(m.group(3)))
        declares[function] = "declare %s @%s(%s) nounwind readnone" % (m.group(5), function, m.group(3))
        return "%s = tail call %s @%s(%s %s) nounwind readnone" % (
            m.group(1), m.group(5), function, m.group(3), m.group(4))
    text = re.sub(r"^(  %\S+) = (sitofp|uitofp|fptosi|fptoui) (<\d x \w+>|\w+) (.+) to (<\d x \w+>|\w+)$",
                  call, text, flags=re.M)
    if re.search(r"\b(sitofp|uitofp|fptosi|fptoui)\b", text):
        fail(name + ": a conversion that is left")
    return text + "".join("\n" + d for d in sorted(declares.values())) + "\n" if declares else text


def compile_module(text, name):
    """Bitcode and the text of what is in it"""
    def opt(*options):
        done = subprocess.run((os.environ["OPT"],) + options,
                              input=text.encode(), stdout=subprocess.PIPE,
                              stderr=subprocess.PIPE)
        if done.returncode:
            fail("%s: LLVM does not take its AIR\n%s\n%s"
                 % (name, done.stderr.decode()[:2000], text[:4000]))
        return done.stdout
    printed = conversions(opt(*PASSES, "-S").decode(), name)
    # The values' names are a third of the bitcode, and nobody reads them
    text    = numbered(printed)
    code    = opt()
    if "@llvm." in printed:
        fail(name + ": something LLVM's own is left\n" + "\n".join(
            l for l in printed.split("\n") if "@llvm." in l)[:2000])
    # For Apple's systems LLVM puts it in a wrapper of 16 byte units
    if code[:4] != b"\xde\xc0\x17\x0b" or len(code) % 16:
        fail(name + ": not wrapped bitcode")
    return code, printed


# ---- .metallib -----------------------------------------------------------

def tag(name, data):
    return name + struct.pack("<H", len(data)) + data


def sized(data, itself=0):
    return struct.pack("<I", len(data) + itself) + data


def metallib(functions, platform, version=(1, 8, 1, 1)):
    """functions: (name, 0 for vertex, 1 for fragment or 2 for kernel,
    vertex attributes, bitcode). An entry has the tags Apple's metallib
    writes, in its order: MDSZ is the size of the function's bitcode."""
    entries = public = private = code = b""
    for name, stage, attributes, blob in functions:
        infos = b""
        if attributes:
            infos += tag(b"VATT", struct.pack("<H", len(attributes))
                + b"".join(a[0].encode() + b"\0"
                           + struct.pack("<H", a[1] | 0x8000)
                           for a in attributes))
            infos += tag(b"VATY", struct.pack("<H", len(attributes))
                + bytes(a[2] for a in attributes))
        entries += sized(tag(b"NAME", name.encode() + b"\0")
            + tag(b"TYPE", bytes([stage]))
            + tag(b"HASH", hashlib.sha256(blob).digest())
            + tag(b"MDSZ", struct.pack("<Q", len(blob)))
            + tag(b"OFFT", struct.pack("<3Q", len(public), len(private), len(code)))
            + tag(b"VERS", struct.pack("<4H", *version)) + b"ENDT", 4)
        public  += sized(infos + b"ENDT")
        private += sized(b"ENDT")
        code    += blob
    start    = 88
    at       = start + 4 + len(entries)
    private += bytes(-(at + len(public) + len(private)) % 16)
    places   = (start, len(entries), at, len(public), at + len(public),
                len(private), at + len(public) + len(private), len(code))
    size     = places[6] + places[7]
    return b"MTLB" + struct.pack("<3H2B2H", platform, 2, 2, 0, 0, 0, 0) \
        + struct.pack("<9Q", size, *places) \
        + struct.pack("<I", len(functions)) + entries + public + private + code


# ---- all of them ---------------------------------------------------------

STAGES = {"vertex": 0, "fragment": 1, "kernel": 2}


def one(work, module):
    path = os.path.join(work, module)
    with open(path + ".spv", "rb") as f:
        data = f.read()
    words  = struct.unpack("<%dI" % (len(data) // 4), data)
    shader = Shader(words, "main0", module)
    made   = [(shader, "", (1, 8, 1, 1))]
    if shader.atomics:
        made.append((Shader(words, "main0", module, True), ".later", (2, 0, 2, 0)))
    for shader, ending, version in reversed(made):
        for target, triple, sdk, platform in TARGETS:
            code, printed = compile_module(shader.module(target, triple, sdk), module)
            with open("%s.%s%s.metallib" % (path, target, ending), "wb") as f:
                f.write(metallib([("main0", STAGES[shader.model], shader.attributes(), code)],
                                 platform, version))
    with open(path + ".ll", "w") as f:
        f.write(printed)


def main():
    if len(sys.argv) < 3:
        fail("usage: gen_air.py <work dir> <name> ...")
    if not os.environ.get("OPT"):
        fail("OPT has to name the opt of LLVM 3.5")
    probe = subprocess.run(
        (os.environ["OPT"], "-instcombine", "-S"), stdout=subprocess.PIPE,
        input=b"define float @f() {\n  %a = fsub float 60.5, 1280.0\n"
              b"  ret float %a\n}\n").stdout
    if b"ret float -1.219500e+03" not in probe:
        fail("this opt does not fold constants: build it without optimization "
             "(tools/metal/build_opt.sh)")
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        for done in pool.map(lambda m: one(sys.argv[1], m), sys.argv[2:]):
            pass


main()
