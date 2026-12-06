#!/usr/bin/env python3
"""
armrecomp.py — Rekompiler statis ARMv7 (Thumb-2 + VFPv3 + NEON) eboot Vita → C.

Masukan (dari TOOLS/vita_elf_prep.py + llvm-objdump):
  WORK/funcs.tsv, WORK/imports.tsv, WORK/linked.elf, WORK/raw.s
  raw.s = llvm-objdump -d --triple=thumbv7a-none-eabi --mcpu=cortex-a9 --mattr=+neon,+vfp3,+fp16
          --stop-address=<awal stub> WORK/linked.elf
Keluaran: OUT/recomp_NNN.c, OUT/recomp_funcs.h, OUT/recomp_table.c, OUT/coverage.txt

Prinsip:
- Instruksi didekode dari titik masuk fungsi secara rekursif (bukan sapuan linear), sehingga
  pool konstanta di sela kode tidak dianggap instruksi.
- Setiap instruksi yang belum didukung menghasilkan UNIMPL(addr) dan dicatat di coverage.txt.
  Tidak ada tebakan perilaku: instruksi tak dikenal tidak diterjemahkan diam-diam.
"""
import bisect, collections, os, re, struct, subprocess, sys

COND = ["eq", "ne", "hs", "lo", "mi", "pl", "vs", "vc", "hi", "ls", "ge", "lt", "gt", "le", "al", "cs", "cc"]
COND_C = {
    "eq": "c->Z", "ne": "!c->Z", "hs": "c->C", "cs": "c->C", "lo": "!c->C", "cc": "!c->C",
    "mi": "c->N", "pl": "!c->N", "vs": "c->V", "vc": "!c->V", "hi": "(c->C && !c->Z)",
    "ls": "(!c->C || c->Z)", "ge": "(c->N == c->V)", "lt": "(c->N != c->V)",
    "gt": "(!c->Z && c->N == c->V)", "le": "(c->Z || c->N != c->V)", "al": "1",
}
REG = {f"r{i}": i for i in range(13)}
REG.update(sp=13, lr=14, pc=15, r13=13, r14=14, r15=15, ip=12, fp=11, sb=9, sl=10)

def R(n):
    return f"c->r[{n}]"

class Unsupported(Exception):
    pass

# ------------------------------------------------------------------ operand parsing
def split_ops(s):
    out, depth, cur = [], 0, ""
    for ch in s:
        if ch in "[{":
            depth += 1
        elif ch in "]}":
            depth -= 1
        if ch == "," and depth == 0:
            out.append(cur.strip()); cur = ""
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out

def imm(s):
    s = s.strip()
    if not s.startswith("#"):
        raise Unsupported(f"bukan imm: {s}")
    v = s[1:]
    if re.match(r"^-?0x[0-9a-f]+$", v):
        return int(v, 16)
    if re.match(r"^-?\d+$", v):
        return int(v)
    raise Unsupported(f"imm: {s}")

def fimm(s):
    return float(s.strip()[1:])

def reg(s):
    s = s.strip().rstrip("!")
    if s in REG:
        return REG[s]
    raise Unsupported(f"reg: {s}")

def vreg(s):
    s = s.strip()
    m = re.match(r"^([sdq])(\d+)(\[\d+\])?$", s)
    if not m:
        raise Unsupported(f"vreg: {s}")
    return m.group(1), int(m.group(2)), (int(m.group(3)[1:-1]) if m.group(3) else None)

def u32(x):
    return f"0x{x & 0xFFFFFFFF:X}u"

# ------------------------------------------------------------------ flexible operand2
def shift_expr(rexpr, sh):
    m = re.match(r"^(lsl|lsr|asr|ror)\s+#(0x[0-9a-f]+|\d+)$", sh) or re.match(r"^(rrx)$", sh)
    if not m:
        m2 = re.match(r"^(lsl|lsr|asr|ror)\s+(r\d+|lr|sp|ip)$", sh)
        if m2:
            t = {"lsl": "LSL", "lsr": "LSR", "asr": "ASR", "ror": "ROR"}[m2.group(1)]
            return f"{t}R({rexpr}, {R(reg(m2.group(2)))})", None
        raise Unsupported(f"shift {sh}")
    if m.group(1) == "rrx":
        return f"(({rexpr}) >> 1 | ((uint32_t)c->C << 31))", f"(({rexpr}) & 1)"
    t, n = m.group(1), int(m.group(2), 0)
    if t == "lsl":
        return (f"(({rexpr}) << {n})", f"((({rexpr}) >> {32 - n}) & 1)") if n else (rexpr, None)
    if t == "lsr":
        n = n or 32
        return (f"(uint32_t)((uint64_t)({rexpr}) >> {n})", f"((({rexpr}) >> {n - 1}) & 1)")
    if t == "asr":
        n = n or 32
        return (f"(uint32_t)((int64_t)(int32_t)({rexpr}) >> {n})", f"((uint32_t)((int64_t)(int32_t)({rexpr}) >> {n - 1}) & 1)")
    if t == "ror":
        return (f"ROR({rexpr}, {n})", f"((({rexpr}) >> {n - 1}) & 1)")

def op2(ops):
    """ops = sisa operand setelah Rd/Rn. Kembalikan (ekspresi, carry_expr_or_None)."""
    if ops[0].startswith("#"):
        return u32(imm(ops[0])), None
    r = R(reg(ops[0]))
    if len(ops) == 1:
        return r, None
    return shift_expr(r, ops[1])

# ------------------------------------------------------------------ memori
def mem_operand(m, addr):
    """Parse [rn, ...] (+ post-index). Kembalikan (alamat_ekspr, writeback_stmt, base_reg)."""
    s = m.strip()
    mm = re.match(r"^\[([^\]]*)\](!?)(?:,\s*(.*))?$", s)
    if not mm:
        raise Unsupported(f"mem {s}")
    inner, pre_wb, post = mm.group(1), mm.group(2), mm.group(3)
    parts = split_ops(inner)
    if parts[0] == "pc":
        if len(parts) == 2 and parts[1].startswith("#"):
            base = ((addr + 4) & ~3) + imm(parts[1])
            return u32(base), None, None
        raise Unsupported("pc-rel kompleks")
    rn = reg(parts[0])
    if len(parts) == 1:
        off = "0u"
    elif parts[1].startswith("#"):
        off = u32(imm(parts[1]))
    else:
        neg = parts[1].startswith("-")
        rm = R(reg(parts[1].lstrip("-")))
        if len(parts) == 3:
            rm = shift_expr(rm, parts[2])[0]
        off = f"(0u - {rm})" if neg else rm
    if post:
        if post.startswith("#"):
            poff = u32(imm(post))
        else:
            poff = R(reg(post))
        return R(rn), f"{R(rn)} = {R(rn)} + {poff};", rn
    a = f"({R(rn)} + {off})"
    wb = f"{R(rn)} = {a};" if pre_wb else None
    return a, wb, rn

LD = {"ldr": ("LD32", ""), "ldrb": ("LD8", ""), "ldrh": ("LD16", ""), "ldrsb": ("LD8", "(uint32_t)(int32_t)(int8_t)"),
      "ldrsh": ("LD16", "(uint32_t)(int32_t)(int16_t)")}
ST = {"str": "ST32", "strb": "ST8", "strh": "ST16"}

def reglist(s):
    s = s.strip()
    assert s[0] == "{" and s[-1] == "}"
    out = []
    for p in s[1:-1].split(","):
        p = p.strip()
        if "-" in p:
            a, b = p.split("-")
            if a[0] in "sdq":
                k, x, _ = vreg(a); _, y, _ = vreg(b)
                out += [(k, i) for i in range(x, y + 1)]
            else:
                out += list(range(reg(a), reg(b) + 1))
        elif p[0] in "sdq" and p not in ("sp", "sb", "sl"):
            k, x, _ = vreg(p); out.append((k, x))
        else:
            out.append(reg(p))
    return out

# ------------------------------------------------------------------ VFP/NEON helpers
def vget(v, ty="f32"):
    k, n, lane = v
    if k == "s":
        return f"SF({n})" if ty == "f32" else f"c->s[{n}]"
    if k == "d":
        if lane is not None:
            return f"c->s[{2 * n + lane}]"
        return f"DF({n})" if ty == "f64" else f"DU({n})"
    raise Unsupported("vget q")

def vset(v, expr, ty="f32"):
    k, n, lane = v
    if k == "s":
        return f"SETSF({n}, {expr});" if ty == "f32" else f"c->s[{n}] = {expr};"
    if k == "d":
        if lane is not None:
            return f"c->s[{2 * n + lane}] = {expr};"
        return f"SETDF({n}, {expr});" if ty == "f64" else f"SETDU({n}, {expr});"
    raise Unsupported("vset q")

def lanes(v):
    """Indeks kata 32-bit dari reg d/q."""
    k, n, _ = v
    if k == "d":
        return [2 * n, 2 * n + 1]
    if k == "q":
        return [4 * n + i for i in range(4)]
    raise Unsupported("lanes s")

# ------------------------------------------------------------------ penerjemah instruksi
class Fn:
    def __init__(self, ctx, idx, start, end):
        self.ctx, self.idx, self.start, self.end = ctx, idx, start, end
        self.labels = set()
        self.unimpl = []

def parse_mn(mn):
    """Pisah mnemonic jadi (base, setflags, cond, suffix)."""
    suf = ""
    if "." in mn:
        mn, suf = mn.split(".", 1)
    for c in COND:
        if mn.endswith(c) and len(mn) > len(c):
            base = mn[:-len(c)]
            if base in KNOWN or (base.endswith("s") and base[:-1] in KNOWN):
                mn, cond = base, c
                break
    else:
        cond = None
    sf = False
    if mn not in KNOWN and mn.endswith("s") and mn[:-1] in KNOWN:
        mn, sf = mn[:-1], True
    return mn, sf, cond, suf

KNOWN = set("""mov mvn movw movt add adc sub sbc rsb rsc mul mla mls smull umull smlal umlal and orr eor bic orn
lsl lsr asr ror rrx cmp cmn tst teq ubfx sbfx bfi bfc uxtb uxth sxtb sxth uxtab uxtah sxtab sxtah clz rev rev16 revsh rbit uqsub8
addw subw adr b bl blx bx cbz cbnz tbb tbh push pop ldm ldmia ldmdb stm stmia stmdb ldr ldrb ldrh ldrsb ldrsh ldrd str strb strh strd
ldrex strex ldrexb strexb ldrexh strexh ldrexd strexd clrex mrc vcvtb dmb dsb isb nop hint pld it ite itt itet itte itee ittt itett ittee
vldr vstr vmov vadd vsub vmul vdiv vneg vabs vsqrt vmla vmls vnmul vnmla vnmls vcmp vcmpe vmrs vmsr vcvt vpush vpop
vldmia vstmia vldm vstm vldmdb vstmdb vmin vmax vdup vorr vand vbic veor vmvn vbif vbit vbsl vpadd vrsqrte vrsqrts vrecpe vrecps vceq vcgt vcge
vclt vcle vext vrev64 vrev32 vtrn vzip vuzp vmovn vqmovn vshr vshl vsli vsri vld1 vst1 vld2 vst2 vswp vacgt vacge sdiv udiv bkpt udf""".split())

def tr(fn, addr, size, mn, opstr, raw):
    """Terjemahkan satu instruksi → list baris C. Raise Unsupported bila belum didukung."""
    base, sf, cond, suf = parse_mn(mn)
    ops = split_ops(opstr) if opstr else []
    nxt = addr + size
    L = []
    E = L.append
    ctx = fn.ctx

    def setnz(e):
        E(f"{{ uint32_t _t = {e}; c->N = _t >> 31; c->Z = _t == 0; }}")

    if base in ("dmb", "dsb") and not cond:
        return ("seq", ["__atomic_thread_fence(__ATOMIC_SEQ_CST);"])
    if base in ("nop", "hint", "pld", "dmb", "dsb", "isb", "clrex") or base.startswith("it"):
        return ("seq", [])
    if base in ("bkpt", "udf"):
        # perangkap disengaja (mis. setelah pesan assert): perilaku asli = berhenti
        return ("ret", [f"TRAP(0x{addr:08X}u); return;"])

    if base == "uqsub8" and len(ops) == 3:
        d, n, m = R(reg(ops[0])), R(reg(ops[1])), R(reg(ops[2]))
        E(f"{{ uint32_t _a = {n}, _b = {m}, _v = 0; for (int _i = 0; _i < 32; _i += 8) {{ uint32_t _x = (_a >> _i) & 255u, _y = (_b >> _i) & 255u; if (_x > _y) _v |= (_x - _y) << _i; }} {d} = _v; }}")
        return ("seq", L)
    if base == "ssat" and len(ops) in (3, 4):
        # Flag Q (sticky) tidak dimodelkan.
        d, bits = reg(ops[0]), imm(ops[1])
        v = R(reg(ops[2]))
        if len(ops) == 4:
            v, _ = shift_expr(v, ops[3])
        hi = (1 << (bits - 1)) - 1
        E(f"{{ int32_t _v = (int32_t)({v}); {R(d)} = (uint32_t)(_v > {hi} ? {hi} : _v < -{hi} - 1 ? -{hi} - 1 : _v); }}")
        return ("seq", L)
    # ---- data processing
    if base in ("mov", "mvn"):
        d = reg(ops[0])
        if d == 15:
            raise Unsupported("mov pc")
        e, cy = op2(ops[1:])
        if base == "mvn":
            e = f"~({e})"
        E(f"{{ uint32_t _v = {e};" + (f" c->C = {cy};" if sf and cy else "") + f" {R(d)} = _v; }}")
        if sf:
            setnz(R(d))
    elif base == "movw":
        if addr in ctx.var_patch:   # variabel import: alamat ditentukan saat link (recomp_vars.h)
            E(f"{R(reg(ops[0]))} = ({ctx.var_patch[addr][0]} & 0xFFFFu);")
        else:
            E(f"{R(reg(ops[0]))} = {u32(imm(ops[1]) & 0xFFFF)};")
    elif base == "movt":
        d = reg(ops[0])
        if addr in ctx.var_patch:
            E(f"{R(d)} = ({R(d)} & 0xFFFFu) | ({ctx.var_patch[addr][0]} & 0xFFFF0000u);")
        else:
            E(f"{R(d)} = ({R(d)} & 0xFFFFu) | {u32((imm(ops[1]) & 0xFFFF) << 16)};")
    elif base in ("add", "adc", "sub", "sbc", "rsb", "addw", "subw", "cmp", "cmn"):
        if base in ("cmp", "cmn"):
            d, n, rest = None, reg(ops[0]), ops[1:]
            sf = True
        elif len(ops) == 2 or (len(ops) == 3 and not ops[1].startswith("#") and ops[2].startswith(("lsl", "lsr", "asr", "ror"))):
            d = n = reg(ops[0]); rest = ops[1:]
        else:
            d, n, rest = reg(ops[0]), reg(ops[1]), ops[2:]
        if d == 15:
            raise Unsupported("write pc")
        a = f"{((addr + 4) & ~3):#x}u" if n == 15 else R(n)
        b, _ = op2(rest)
        kind = {"add": "ADD", "addw": "ADD", "cmn": "ADD", "adc": "ADC", "sub": "SUB", "subw": "SUB", "cmp": "SUB",
                "sbc": "SBC", "rsb": "RSB"}[base]
        if kind == "RSB":
            a, b, kind = b, a, "SUB"
        if sf:
            tgt = f"{R(d)} = " if d is not None else ""
            E(f"{{ uint32_t _a = {a}, _b = {b}; {tgt}{kind}F(c, _a, _b); }}" if d is not None
              else f"{{ uint32_t _a = {a}, _b = {b}; (void){kind}F(c, _a, _b); }}")
        else:
            expr = {"ADD": f"{a} + {b}", "SUB": f"{a} - {b}", "ADC": f"{a} + {b} + c->C",
                    "SBC": f"{a} - {b} - !c->C"}[kind]
            E(f"{R(d)} = {expr};")
    elif base in ("and", "orr", "eor", "bic", "orn", "tst", "teq"):
        if base in ("tst", "teq"):
            d, n, rest, sf = None, reg(ops[0]), ops[1:], True
        elif len(ops) == 2 or (len(ops) == 3 and ops[2].startswith(("lsl", "lsr", "asr", "ror"))):
            d = n = reg(ops[0]); rest = ops[1:]
        else:
            d, n, rest = reg(ops[0]), reg(ops[1]), ops[2:]
        b, cy = op2(rest)
        o = {"and": "&", "tst": "&", "orr": "|", "eor": "^", "teq": "^", "bic": "& ~", "orn": "| ~"}[base]
        e = f"({R(n)} {o}({b}))"
        if d is not None:
            E(f"{{ uint32_t _v = {e};" + (f" c->C = {cy};" if sf and cy else "") + f" {R(d)} = _v; }}")
            if sf:
                setnz(R(d))
        else:
            if cy:
                E(f"c->C = {cy};")
            setnz(e)
    elif base in ("lsl", "lsr", "asr", "ror"):
        if len(ops) == 2:
            d = n = reg(ops[0]); sh = ops[1]
        else:
            d, n, sh = reg(ops[0]), reg(ops[1]), ops[2]
        if sh.startswith("#"):
            e, cy = shift_expr(R(n), f"{base} {sh}")
        else:
            t = base.upper()
            e, cy = f"{t}R({R(n)}, {R(reg(sh))})", None
            if sf:
                E(f"c->C = {t}RC(c, {R(n)}, {R(reg(sh))});")
        E(f"{{ uint32_t _v = {e};" + (f" c->C = {cy};" if sf and cy else "") + f" {R(d)} = _v; }}")
        if sf:
            setnz(R(d))
    elif base in ("mul", "mla", "mls"):
        if base == "mul":
            d = reg(ops[0])
            n, m = (reg(ops[1]), reg(ops[2])) if len(ops) == 3 else (reg(ops[0]), reg(ops[1]))
            E(f"{R(d)} = {R(n)} * {R(m)};")
        else:
            d, n, m, a = map(reg, ops)
            E(f"{R(d)} = {R(a)} {'+' if base == 'mla' else '-'} {R(n)} * {R(m)};")
        if sf:
            setnz(R(d))
    elif base in ("smull", "umull", "smlal", "umlal"):
        lo, hi, n, m = map(reg, ops)
        t = "int64_t" if base[0] == "s" else "uint64_t"
        c32 = "int32_t" if base[0] == "s" else "uint32_t"
        acc = f" + (({t})(((uint64_t){R(hi)} << 32) | {R(lo)}))" if base.endswith("lal") else ""
        E(f"{{ uint64_t _p = (uint64_t)(({t})({c32}){R(n)} * ({t})({c32}){R(m)}{acc}); {R(lo)} = (uint32_t)_p; {R(hi)} = (uint32_t)(_p >> 32); }}")
    elif base in ("sdiv", "udiv"):
        d, n, m = map(reg, ops)
        t = "int32_t" if base == "sdiv" else "uint32_t"
        E(f"{R(d)} = {R(m)} ? (uint32_t)(({t}){R(n)} / ({t}){R(m)}) : 0;")
    elif base in ("ubfx", "sbfx"):
        d, n = reg(ops[0]), reg(ops[1]); lsb, w = imm(ops[2]), imm(ops[3])
        if base == "ubfx":
            E(f"{R(d)} = ({R(n)} >> {lsb}) & {u32((1 << w) - 1)};")
        else:
            E(f"{R(d)} = (uint32_t)((int32_t)({R(n)} << {32 - lsb - w}) >> {32 - w});")
    elif base == "bfi":
        d, n = reg(ops[0]), reg(ops[1]); lsb, w = imm(ops[2]), imm(ops[3])
        mask = ((1 << w) - 1) << lsb
        E(f"{R(d)} = ({R(d)} & {u32(~mask)}) | (({R(n)} << {lsb}) & {u32(mask)});")
    elif base == "bfc":
        d = reg(ops[0]); lsb, w = imm(ops[1]), imm(ops[2])
        E(f"{R(d)} &= {u32(~(((1 << w) - 1) << lsb))};")
    elif base in ("uxtb", "uxth", "sxtb", "sxth"):
        d = reg(ops[0]); n = reg(ops[1]) if len(ops) > 1 else d
        src = R(n)
        if len(ops) > 2:
            src = f"ROR({src}, {imm(ops[2].split()[-1])})"
        c_ = {"uxtb": "(uint8_t)", "uxth": "(uint16_t)", "sxtb": "(uint32_t)(int32_t)(int8_t)", "sxth": "(uint32_t)(int32_t)(int16_t)"}[base]
        E(f"{R(d)} = {c_}({src});")
    elif base in ("uxtab", "uxtah", "sxtab", "sxtah"):
        d, n, m_ = reg(ops[0]), reg(ops[1]), reg(ops[2])
        src = R(m_)
        if len(ops) > 3:
            src = f"ROR({src}, {imm(ops[3].split()[-1])})"
        c_ = {"uxtab": "(uint8_t)", "uxtah": "(uint16_t)", "sxtab": "(uint32_t)(int32_t)(int8_t)", "sxtah": "(uint32_t)(int32_t)(int16_t)"}[base]
        E(f"{R(d)} = {R(n)} + {c_}({src});")
    elif base == "clz":
        d, n = reg(ops[0]), reg(ops[1])
        E(f"{R(d)} = {R(n)} ? (uint32_t)__builtin_clz({R(n)}) : 32u;")
    elif base in ("rev", "rev16", "revsh", "rbit"):
        d, n = reg(ops[0]), reg(ops[1])
        f = {"rev": "__builtin_bswap32({})", "rev16": "((({0} >> 8) & 0x00FF00FFu) | (({0} << 8) & 0xFF00FF00u))",
             "revsh": "(uint32_t)(int32_t)(int16_t)__builtin_bswap16((uint16_t){})", "rbit": "RBIT({})"}[base]
        E(f"{R(d)} = {f.format(R(n))};")
    elif base == "adr":
        d = reg(ops[0])
        m = re.search(r"0x([0-9a-f]+)", raw.split("@")[-1]) if "@" in raw else None
        v = ((addr + 4) & ~3) + imm(ops[1])
        E(f"{R(d)} = {u32(v)};")

    # ---- load/store
    elif base in LD:
        t = reg(ops[0])
        a, wb, _ = mem_operand(",".join(ops[1:]), addr)
        f, cast = LD[base]
        if t == 15:
            raise Unsupported("ldr pc")
        E(f"{{ uint32_t _a = {a}; uint32_t _v = {cast}{f}(_a); {wb or ''} {R(t)} = _v; }}")
    elif base in ST:
        t = reg(ops[0])
        a, wb, _ = mem_operand(",".join(ops[1:]), addr)
        E(f"{{ uint32_t _a = {a}; {ST[base]}(_a, {R(t)}); {wb or ''} }}")
    elif base == "ldrd":
        t1, t2 = reg(ops[0]), reg(ops[1])
        a, wb, _ = mem_operand(",".join(ops[2:]), addr)
        E(f"{{ uint32_t _a = {a}; uint32_t _x = LD32(_a), _y = LD32(_a + 4); {wb or ''} {R(t1)} = _x; {R(t2)} = _y; }}")
    elif base == "strd":
        t1, t2 = reg(ops[0]), reg(ops[1])
        a, wb, _ = mem_operand(",".join(ops[2:]), addr)
        E(f"{{ uint32_t _a = {a}; ST32(_a, {R(t1)}); ST32(_a + 4, {R(t2)}); {wb or ''} }}")
    elif base in ("ldrex", "ldrexb", "ldrexh"):
        t = reg(ops[0]); a, _, _ = mem_operand(ops[1], addr)
        E(f"{R(t)} = {dict(ldrex='LD32', ldrexb='LD8', ldrexh='LD16')[base]}(EXCL_MON(c, {a}));")
    elif base == "ldrexd":
        t1, t2 = reg(ops[0]), reg(ops[1]); a, _, _ = mem_operand(ops[2], addr)
        E(f"{{ uint64_t _v = LDREXD(c, {a}); {R(t1)} = (uint32_t)_v; {R(t2)} = (uint32_t)(_v >> 32); }}")
    elif base == "strexd":
        s_, t1, t2 = reg(ops[0]), reg(ops[1]), reg(ops[2]); a, _, _ = mem_operand(ops[3], addr)
        E(f"{R(s_)} = STREXD(c, {a}, ((uint64_t){R(t2)} << 32) | {R(t1)});")
    elif base in ("strex", "strexb", "strexh"):
        s, t = reg(ops[0]), reg(ops[1]); a, _, _ = mem_operand(ops[2], addr)
        E(f"{R(s)} = STREX{dict(strex='', strexb='8', strexh='16')[base]}(c, {a}, {R(t)});")
    elif base == "mrc" and opstr.replace(" ", "").endswith("c13,c0,#0x3") and opstr.startswith("p15"):
        # TPIDRURO (thread pointer user read-only) → disediakan runtime per thread
        E(f"{R(reg(ops[2]))} = rt_tpidruro(c);")
    elif base == "vcvtb" and suf in ("f32.f16", "f16.f32") and len(ops) == 2:
        # half-precision di bagian bawah register s (VCVTB)
        d, m_ = vreg(ops[0]), vreg(ops[1])
        if suf == "f32.f16":
            E(f"SETSF({d[1]}, HALF_TO_F32((uint16_t)c->s[{m_[1]}]));")
        else:
            E(f"c->s[{d[1]}] = (c->s[{d[1]}] & 0xFFFF0000u) | F32_TO_HALF(SF({m_[1]}));")
    elif base in ("push", "stmdb") and (base == "push" or ops[0] in ("sp!",)):
        lst = reglist(ops[-1])
        E(f"{{ uint32_t _sp = c->r[13] - {4 * len(lst)}u; c->r[13] = _sp;")
        for i, r in enumerate(lst):
            E(f"  ST32(_sp + {4 * i}u, {R(r)});")
        E("}")
    elif base in ("pop", "ldm", "ldmia") and (base == "pop" or ops[0] == "sp!"):
        lst = reglist(ops[-1])
        E(f"{{ uint32_t _sp = c->r[13];")
        for i, r in enumerate(lst):
            if r == 15:
                E(f"  c->ret_pc = LD32(_sp + {4 * i}u);")
            elif r != 13:
                E(f"  {R(r)} = LD32(_sp + {4 * i}u);")
        E(f"  c->r[13] = _sp + {4 * len(lst)}u; }}")
        if 15 in lst:
            E("RETURN();")
            return ("ret", L)
    elif base in ("ldm", "ldmia", "stm", "stmia", "stmdb", "ldmdb"):
        rn_s = ops[0]; wbk = rn_s.endswith("!"); rn = reg(rn_s)
        lst = reglist(ops[1])
        if 15 in lst:
            raise Unsupported("ldm pc")
        db = base.endswith("db")
        E(f"{{ uint32_t _b = {R(rn)}" + (f" - {4 * len(lst)}u" if db else "") + ";")
        for i, r in enumerate(lst):
            if base.startswith("ld"):
                if r == rn and wbk:
                    continue
                E(f"  {R(r)} = LD32(_b + {4 * i}u);")
            else:
                E(f"  ST32(_b + {4 * i}u, {R(r)});")
        if wbk and not (base.startswith("ld") and rn in lst):
            E(f"  {R(rn)} = _b" + (f";" if db else f" + {4 * len(lst)}u;"))
        E("}")

    # ---- branch
    elif base in ("b", "bl", "blx", "bx", "cbz", "cbnz"):
        return branch(fn, addr, nxt, base, cond, ops, L)
    elif base in ("tbb", "tbh"):
        return ("tb", L)

    # ---- VFP
    elif base in ("vldr", "vstr"):
        v = vreg(ops[0]); a, wb, _ = mem_operand(ops[1], addr)
        k, n, _ = v
        if base == "vldr":
            E(f"c->s[{n}] = LD32({a});" if k == "s" else f"{{ uint32_t _a = {a}; c->s[{2*n}] = LD32(_a); c->s[{2*n+1}] = LD32(_a + 4); }}")
        else:
            E(f"ST32({a}, c->s[{n}]);" if k == "s" else f"{{ uint32_t _a = {a}; ST32(_a, c->s[{2*n}]); ST32(_a + 4, c->s[{2*n+1}]); }}")
    elif base in ("vldmdb", "vstmdb"):
        rn = reg(ops[0]); lst = reglist(ops[1])
        words = []
        for k, n in lst:
            words += [n] if k == "s" else [2 * n, 2 * n + 1]
        E(f"{{ uint32_t _b = {R(rn)} - {4 * len(words)}u;")
        for i, w in enumerate(words):
            E(f"  ST32(_b + {4*i}u, c->s[{w}]);" if base == "vstmdb" else f"  c->s[{w}] = LD32(_b + {4*i}u);")
        if ops[0].endswith("!"):
            E(f"  {R(rn)} = _b;")
        E("}")
    elif base in ("vpush", "vpop", "vldmia", "vstmia", "vldm", "vstm"):
        if base in ("vpush", "vpop"):
            rn, wbk = 13, True
            lst = reglist(ops[0])
        else:
            rn, wbk = reg(ops[0]), ops[0].endswith("!")
            lst = reglist(ops[1])
        words = []
        for k, n in lst:
            words += [n] if k == "s" else [2 * n, 2 * n + 1]
        if base == "vpush":
            E(f"{{ uint32_t _b = c->r[13] - {4 * len(words)}u; c->r[13] = _b;")
            for i, w in enumerate(words):
                E(f"  ST32(_b + {4*i}u, c->s[{w}]);")
            E("}")
        else:
            st = base in ("vstmia", "vstm")
            E(f"{{ uint32_t _b = {R(rn)};")
            for i, w in enumerate(words):
                E(f"  ST32(_b + {4*i}u, c->s[{w}]);" if st else f"  c->s[{w}] = LD32(_b + {4*i}u);")
            if wbk:
                E(f"  {R(rn)} = _b + {4 * len(words)}u;")
            E("}")
    elif base == "vmov" and suf in ("", "f32", "f64", "32") and not opstr.startswith(("q",)) :
        vmov(ops, suf, L)
    elif base in ("vadd", "vsub", "vmul", "vdiv", "vmla", "vmls", "vnmul", "vnmla", "vnmls", "vneg", "vabs", "vsqrt",
                  "vmin", "vmax") and suf in ("f32", "f64") and ops[0][0] in "sd" and not (suf == "f32" and ops[0][0] == "d"):
        ty = suf
        g = lambda o: vget(vreg(o), ty)
        d = vreg(ops[0])
        if base in ("vneg", "vabs", "vsqrt"):
            f = {"vneg": "-({})", "vabs": "fabs{}({{}})".format("f" if ty == "f32" else ""), "vsqrt": "sqrt{}({{}})".format("f" if ty == "f32" else "")}[base]
            E(vset(d, f.format(g(ops[1])), ty))
        else:
            a, b = (ops[1], ops[2]) if len(ops) == 3 else (ops[0], ops[1])
            A, B, D = g(a), g(b), g(ops[0])
            e = {"vadd": f"{A} + {B}", "vsub": f"{A} - {B}", "vmul": f"{A} * {B}", "vdiv": f"{A} / {B}",
                 "vmla": f"{D} + {A} * {B}", "vmls": f"{D} - {A} * {B}", "vnmul": f"-({A} * {B})",
                 "vnmla": f"-{D} - {A} * {B}", "vnmls": f"-{D} + {A} * {B}",
                 "vmin": f"FMIN({A}, {B})", "vmax": f"FMAX({A}, {B})"}[base]
            E(vset(d, e, ty))
    elif base in ("vcmp", "vcmpe"):
        ty = suf
        a = vget(vreg(ops[0]), ty)
        b = "0.0" if ops[1].startswith("#0") else vget(vreg(ops[1]), ty)
        E(f"VCMP(c, {a}, {b});")
    elif base == "vmrs":
        if ops[0] == "APSR_nzcv":
            E("c->N = c->fN; c->Z = c->fZ; c->C = c->fC; c->V = c->fV;")
        else:
            E(f"{R(reg(ops[0]))} = FPSCR_GET(c);")
    elif base == "vmsr":
        E(f"FPSCR_SET(c, {R(reg(ops[1]))});")
    elif base == "vcvt" and ops[0][0] in "sd" and len(ops) == 2 and not (
            suf in ("f32.s32", "f32.u32", "s32.f32", "u32.f32") and ops[0][0] == ops[1][0] == "d"):   # d,d = NEON dua lane
        vcvt(suf, ops, L)
    else:
        neon(base, suf, ops, L)
    return ("seq", L)

def vmov(ops, suf, L):
    E = L.append
    if len(ops) == 2:
        a, b = ops
        if a[0] == "d" and suf == "f32" and b.startswith("#"):
            # NEON: nilai f32 yang sama di kedua lane (bukan satu nilai f64)
            for w in lanes(vreg(a)):
                E(f"SETSF({w}, {fimm(b)!r}f);")
        elif a[0] in "sd" and b.startswith("#"):
            k, n, _ = vreg(a)
            E(vset((k, n, None), f"{fimm(b)!r}f" if k == "s" else repr(fimm(b)), "f32" if k == "s" else "f64"))
        elif a[0] == "s" and b[0] == "s":
            E(f"c->s[{vreg(a)[1]}] = c->s[{vreg(b)[1]}];")
        elif a[0] == "d" and b[0] == "d" and "[" not in a + b:
            x, y = vreg(a)[1], vreg(b)[1]
            E(f"c->s[{2*x}] = c->s[{2*y}]; c->s[{2*x+1}] = c->s[{2*y+1}];")
        elif a[0] == "s" and b[0] in "rlsi" and b[0] != "s":
            E(f"c->s[{vreg(a)[1]}] = {R(reg(b))};")
        elif a[0] in "rli" and b[0] == "s":
            E(f"{R(reg(a))} = c->s[{vreg(b)[1]}];")
        elif a[0] == "d" and "[" in a:
            k, n, lane = vreg(a); E(f"c->s[{2*n+lane}] = {R(reg(b))};")
        elif "[" in b:
            k, n, lane = vreg(b); E(f"{R(reg(a))} = c->s[{2*n+lane}];")
        else:
            raise Unsupported(f"vmov {ops}")
    elif len(ops) == 3:
        if ops[0][0] == "d":
            n = vreg(ops[0])[1]
            E(f"c->s[{2*n}] = {R(reg(ops[1]))}; c->s[{2*n+1}] = {R(reg(ops[2]))};")
        elif ops[2][0] == "d":
            n = vreg(ops[2])[1]
            E(f"{R(reg(ops[0]))} = c->s[{2*n}]; {R(reg(ops[1]))} = c->s[{2*n+1}];")
        else:
            raise Unsupported(f"vmov {ops}")
    else:
        raise Unsupported(f"vmov {ops}")

def vcvt(suf, ops, L):
    E = L.append
    m = re.match(r"^(f32|f64|s32|u32)\.(f32|f64|s32|u32)$", suf)
    if not m:
        raise Unsupported(f"vcvt.{suf}")
    to, fr = m.groups()
    d, s = vreg(ops[0]), vreg(ops[1])
    if fr == "f32":
        src = f"SF({s[1]})"
    elif fr == "f64":
        src = f"DF({s[1]})"
    elif fr == "s32":
        src = f"(int32_t)c->s[{s[1]}]"
    else:
        src = f"c->s[{s[1]}]"
    if to == "f32":
        E(f"SETSF({d[1]}, (float)({src}));")
    elif to == "f64":
        E(f"SETDF({d[1]}, (double)({src}));")
    elif to == "s32":
        E(f"c->s[{d[1]}] = (uint32_t)CVT_S32((double)({src}));")
    else:
        E(f"c->s[{d[1]}] = CVT_U32((double)({src}));")

# ---- NEON: diproses per lane 32-bit (cukup untuk pola yang dipakai eboot; sisanya Unsupported)
F32_BIN = {"vadd": "{a} + {b}", "vsub": "{a} - {b}", "vmul": "{a} * {b}", "vmin": "FMIN({a}, {b})", "vmax": "FMAX({a}, {b})",
           "vrsqrts": "FRSQRTS({a}, {b})", "vrecps": "FRECPS({a}, {b})"}
def neon(base, suf, ops, L):
    E = L.append
    def isvec(o):
        return o[0] in "dq" and "[" not in o
    # bitwise
    if base in ("vorr", "vand", "vbic", "veor") and all(isvec(o) for o in ops) and len(ops) == 3:
        d, a, b = map(lambda o: lanes(vreg(o)), ops)
        op = {"vorr": "|", "vand": "&", "vbic": "& ~", "veor": "^"}[base]
        E("{ uint32_t _t[4];")
        for i in range(len(d)):
            E(f"  _t[{i}] = c->s[{a[i]}] {op} c->s[{b[i]}];")
        for i in range(len(d)):
            E(f"  c->s[{d[i]}] = _t[{i}];")
        E("}"); return
    if base in ("vbif", "vbit", "vbsl") and len(ops) == 3:
        d, a, b = map(lambda o: lanes(vreg(o)), ops)
        E("{ uint32_t _t[4];")
        for i in range(len(d)):
            D, A, B = f"c->s[{d[i]}]", f"c->s[{a[i]}]", f"c->s[{b[i]}]"
            e = {"vbsl": f"({D} & {A}) | (~{D} & {B})", "vbit": f"({A} & {B}) | ({D} & ~{B})",
                 "vbif": f"({D} & {B}) | ({A} & ~{B})"}[base]
            E(f"  _t[{i}] = {e};")
        for i in range(len(d)):
            E(f"  c->s[{d[i]}] = _t[{i}];")
        E("}"); return
    if base == "vmvn" and len(ops) == 2 and ops[1].startswith("#") is False:
        d, a = lanes(vreg(ops[0])), lanes(vreg(ops[1]))
        for i in range(len(d)):
            E(f"c->s[{d[i]}] = ~c->s[{a[i]}];")
        return
    if base in ("vmov", "vmvn") and suf in ("i32", "i64", "i8", "i16") and ops[1].startswith("#"):
        d = lanes(vreg(ops[0])); v = imm(ops[1])
        if suf == "i64":
            words = [(v & 0xFFFFFFFF), (v >> 32) & 0xFFFFFFFF] * (len(d) // 2)
        elif suf == "i32":
            words = [v & 0xFFFFFFFF] * len(d)
        elif suf == "i16":
            words = [((v & 0xFFFF) * 0x10001)] * len(d)
        else:
            words = [((v & 0xFF) * 0x01010101)] * len(d)
        if base == "vmvn":
            words = [~w & 0xFFFFFFFF for w in words]
        for i in range(len(d)):
            E(f"c->s[{d[i]}] = {u32(words[i])};")
        return
    if base == "vmov" and len(ops) == 2 and all(isvec(o) for o in ops):
        d, a = lanes(vreg(ops[0])), lanes(vreg(ops[1]))
        for i in range(len(d)):
            E(f"c->s[{d[i]}] = c->s[{a[i]}];")
        return
    if base == "vdup" and suf in ("8", "16") and ops[1][0] not in "dq":
        d = lanes(vreg(ops[0]))
        rep = "0x01010101u * (uint8_t)" if suf == "8" else "0x00010001u * (uint16_t)"
        E(f"{{ uint32_t _v = {rep}{R(reg(ops[1]))};")
        for w in d:
            E(f"  c->s[{w}] = _v;")
        E("}"); return
    if base == "vdup" and suf == "32":
        d = lanes(vreg(ops[0]))
        if ops[1][0] == "d":
            k, n, lane = vreg(ops[1]); src = f"c->s[{2*n+lane}]"
        else:
            src = R(reg(ops[1]))
        E(f"{{ uint32_t _v = {src};")
        for w in d:
            E(f"  c->s[{w}] = _v;")
        E("}"); return
    if suf == "f32" and base in F32_BIN and len(ops) == 3:
        d, a = lanes(vreg(ops[0])), lanes(vreg(ops[1]))
        if "[" in ops[2]:
            k, n, lane = vreg(ops[2]); b = [2 * n + lane] * len(d)
        else:
            b = lanes(vreg(ops[2]))
        E("{ float _t[4];")
        for i in range(len(d)):
            E(f"  _t[{i}] = " + F32_BIN[base].format(a=f"WF({a[i]})", b=f"WF({b[i]})") + ";")
        for i in range(len(d)):
            E(f"  SETSF({d[i]}, _t[{i}]);")
        E("}"); return
    if suf == "f32" and base in ("vmla", "vmls") and len(ops) == 3:
        d, a = lanes(vreg(ops[0])), lanes(vreg(ops[1]))
        if "[" in ops[2]:
            k, n, lane = vreg(ops[2]); b = [2 * n + lane] * len(d)
        else:
            b = lanes(vreg(ops[2]))
        s = "+" if base == "vmla" else "-"
        E("{ float _t[4];")
        for i in range(len(d)):
            E(f"  _t[{i}] = WF({d[i]}) {s} WF({a[i]}) * WF({b[i]});")
        for i in range(len(d)):
            E(f"  SETSF({d[i]}, _t[{i}]);")
        E("}"); return
    if suf == "f32" and base == "vpadd" and len(ops) == 3:
        d, a, b = map(lambda o: lanes(vreg(o)), ops)
        if len(d) != 2:
            raise Unsupported("vpadd q")
        E(f"{{ float _x = WF({a[0]}) + WF({a[1]}), _y = WF({b[0]}) + WF({b[1]}); SETSF({d[0]}, _x); SETSF({d[1]}, _y); }}")
        return
    if suf == "f32" and base in ("vneg", "vabs", "vrsqrte", "vrecpe") and len(ops) == 2:
        d, a = lanes(vreg(ops[0])), lanes(vreg(ops[1]))
        f = {"vneg": "-{}", "vabs": "fabsf({})", "vrsqrte": "FRSQRTE({})", "vrecpe": "FRECPE({})"}[base]
        E("{ float _t[4];")
        for i in range(len(d)):
            E(f"  _t[{i}] = {f.format(f'WF({a[i]})')};")
        for i in range(len(d)):
            E(f"  SETSF({d[i]}, _t[{i}]);")
        E("}"); return
    if base in ("vceq", "vcgt", "vcge", "vclt", "vcle", "vacgt", "vacge") and suf in ("f32", "i32", "s32") and len(ops) == 3:
        d, a = lanes(vreg(ops[0])), lanes(vreg(ops[1]))
        zero = ops[2].startswith("#")
        b = None if zero else lanes(vreg(ops[2]))
        op = {"vceq": "==", "vcgt": ">", "vcge": ">=", "vclt": "<", "vcle": "<=", "vacgt": ">", "vacge": ">="}[base]
        E("{ uint32_t _t[4];")
        for i in range(len(d)):
            if suf == "f32":
                A = f"WF({a[i]})"; B = "0.0f" if zero else f"WF({b[i]})"
                if base.startswith("vac"):
                    A, B = f"fabsf({A})", f"fabsf({B})"
            elif suf == "s32":
                A = f"(int32_t)c->s[{a[i]}]"; B = "0" if zero else f"(int32_t)c->s[{b[i]}]"
            else:
                A = f"c->s[{a[i]}]"; B = "0u" if zero else f"c->s[{b[i]}]"
            E(f"  _t[{i}] = ({A} {op} {B}) ? 0xFFFFFFFFu : 0u;")
        for i in range(len(d)):
            E(f"  c->s[{d[i]}] = _t[{i}];")
        E("}"); return
    if base == "vadd" and suf == "i32" and len(ops) == 3:
        d, a, b = map(lambda o: lanes(vreg(o)), ops)
        for i in range(len(d)):
            E(f"c->s[{d[i]}] = c->s[{a[i]}] + c->s[{b[i]}];")
        return
    if base == "vsub" and suf == "i32" and len(ops) == 3:
        d, a, b = map(lambda o: lanes(vreg(o)), ops)
        for i in range(len(d)):
            E(f"c->s[{d[i]}] = c->s[{a[i]}] - c->s[{b[i]}];")
        return
    if base == "vcvt" and len(ops) == 3 and suf in ("s32.f32", "u32.f32", "f32.s32", "f32.u32") and ops[2].startswith("#"):
        # fixed-point: fbits = imm
        d, a = lanes(vreg(ops[0])), lanes(vreg(ops[1])); fb = imm(ops[2])
        for i in range(len(d)):
            e = {"s32.f32": f"c->s[{d[i]}] = (uint32_t)CVT_S32((double)WF({a[i]}) * {float(1 << fb)!r});",
                 "u32.f32": f"c->s[{d[i]}] = CVT_U32((double)WF({a[i]}) * {float(1 << fb)!r});",
                 "f32.s32": f"SETSF({d[i]}, (float)((double)(int32_t)c->s[{a[i]}] / {float(1 << fb)!r}));",
                 "f32.u32": f"SETSF({d[i]}, (float)((double)c->s[{a[i]}] / {float(1 << fb)!r}));"}[suf]
            E(e)
        return
    if base == "vcvt" and len(ops) == 2 and suf in ("f32.s32", "f32.u32", "s32.f32", "u32.f32"):
        d, a = lanes(vreg(ops[0])), lanes(vreg(ops[1]))
        for i in range(len(d)):
            e = {"f32.s32": f"SETSF({d[i]}, (float)(int32_t)c->s[{a[i]}]);",
                 "f32.u32": f"SETSF({d[i]}, (float)c->s[{a[i]}]);",
                 "s32.f32": f"c->s[{d[i]}] = (uint32_t)CVT_S32((double)WF({a[i]}));",
                 "u32.f32": f"c->s[{d[i]}] = CVT_U32((double)WF({a[i]}));"}[suf]
            E(e)
        return
    if base == "vext" and suf in ("32", "64") and len(ops) == 4:
        d, a, b = map(lambda o: lanes(vreg(o)), ops[:3]); n = imm(ops[3]) * (2 if suf == "64" else 1)
        src = a + b
        E("{ uint32_t _t[4];")
        for i in range(len(d)):
            E(f"  _t[{i}] = c->s[{src[i + n]}];")
        for i in range(len(d)):
            E(f"  c->s[{d[i]}] = _t[{i}];")
        E("}"); return
    if base == "vrev32" and suf == "8" and len(ops) == 2:
        d, a = lanes(vreg(ops[0])), lanes(vreg(ops[1]))
        for i in range(len(d)):
            E(f"c->s[{d[i]}] = __builtin_bswap32(c->s[{a[i]}]);")
        return
    if base == "vshl" and suf == "i64" and len(ops) == 3 and ops[2].startswith("#"):
        d, a = lanes(vreg(ops[0])), lanes(vreg(ops[1])); n = imm(ops[2])
        for i in range(0, len(d), 2):
            A = f"(((uint64_t)c->s[{a[i+1]}] << 32) | c->s[{a[i]}])"
            E(f"{{ uint64_t _r = {A} << {n}; c->s[{d[i]}] = (uint32_t)_r; c->s[{d[i+1]}] = (uint32_t)(_r >> 32); }}")
        return
    if base == "vrev64" and suf == "8" and len(ops) == 2:
        d, a = lanes(vreg(ops[0])), lanes(vreg(ops[1]))
        E("{ uint32_t _t[4];")
        for i in range(len(d)):
            E(f"  _t[{i}] = __builtin_bswap32(c->s[{a[i ^ 1]}]);")
        for i in range(len(d)):
            E(f"  c->s[{d[i]}] = _t[{i}];")
        E("}"); return
    if base in ("vsli", "vsri") and suf == "32" and len(ops) == 3:
        d, a = lanes(vreg(ops[0])), lanes(vreg(ops[1])); n = imm(ops[2])
        for i in range(len(d)):
            if base == "vsli":   # geser kiri n (0..31), n bit bawah tujuan dipertahankan
                keep = (1 << n) - 1; moved = f"(c->s[{a[i]}] << {n})"
            else:                # geser kanan n (1..32), n bit atas tujuan dipertahankan
                keep = (0xFFFFFFFF << (32 - n)) & 0xFFFFFFFF; moved = f"(uint32_t)((uint64_t)c->s[{a[i]}] >> {n})"
            E(f"c->s[{d[i]}] = (c->s[{d[i]}] & 0x{keep:X}u) | {moved};")
        return
    if base == "vrev64" and suf == "32" and len(ops) == 2:
        d, a = lanes(vreg(ops[0])), lanes(vreg(ops[1]))
        E("{ uint32_t _t[4];")
        for i in range(len(d)):
            E(f"  _t[{i}] = c->s[{a[i ^ 1]}];")
        for i in range(len(d)):
            E(f"  c->s[{d[i]}] = _t[{i}];")
        E("}"); return
    if base in ("vtrn", "vzip", "vuzp", "vswp") and suf in ("32", "") and len(ops) == 2:
        a, b = lanes(vreg(ops[0])), lanes(vreg(ops[1]))
        n = len(a)
        A = [f"c->s[{x}]" for x in a]; B = [f"c->s[{x}]" for x in b]
        E("{ uint32_t _a[4], _b[4];")
        for i in range(n):
            E(f"  _a[{i}] = {A[i]}; _b[{i}] = {B[i]};")
        if base == "vswp":
            na, nb = [f"_b[{i}]" for i in range(n)], [f"_a[{i}]" for i in range(n)]
        elif base == "vtrn":
            na, nb = [], []
            for i in range(0, n, 2):
                na += [f"_a[{i}]", f"_b[{i}]"]; nb += [f"_a[{i+1}]", f"_b[{i+1}]"]
        elif base == "vzip":
            seq = []
            for i in range(n):
                seq += [f"_a[{i}]", f"_b[{i}]"]
            na, nb = seq[:n], seq[n:]
        else:  # vuzp
            seq = [f"_a[{i}]" for i in range(n)] + [f"_b[{i}]" for i in range(n)]
            na, nb = seq[0::2], seq[1::2]
        for i in range(n):
            E(f"  {A[i]} = {na[i]}; {B[i]} = {nb[i]};")
        E("}"); return
    if base in ("vmovn", "vqmovn") and suf in ("i64", "s32") and len(ops) == 2:
        k, n, _ = vreg(ops[0]); a = lanes(vreg(ops[1]))
        if suf == "i64":
            E(f"{{ uint32_t _x = c->s[{a[0]}], _y = c->s[{a[2]}]; c->s[{2*n}] = _x; c->s[{2*n+1}] = _y; }}")
        else:
            E("{ uint16_t _h[4];")
            for i in range(4):
                E(f"  _h[{i}] = (uint16_t)SAT16((int32_t)c->s[{a[i]}]);")
            E(f"  c->s[{2*n}] = _h[0] | ((uint32_t)_h[1] << 16); c->s[{2*n+1}] = _h[2] | ((uint32_t)_h[3] << 16); }}")
        return
    if base in ("vshr", "vshl") and suf in ("s32", "u32", "i32") and len(ops) == 3 and ops[2].startswith("#"):
        d, a = lanes(vreg(ops[0])), lanes(vreg(ops[1])); n = imm(ops[2])
        for i in range(len(d)):
            if base == "vshl":
                E(f"c->s[{d[i]}] = c->s[{a[i]}] << {n};")
            elif suf == "s32":
                E(f"c->s[{d[i]}] = (uint32_t)((int32_t)c->s[{a[i]}] >> {n});")
            else:
                E(f"c->s[{d[i]}] = c->s[{a[i]}] >> {n};")
        return
    if base in ("vshr", "vshl") and suf in ("i64", "u64", "s64") and len(ops) == 3 and ops[2].startswith("#"):
        d, a = lanes(vreg(ops[0])), lanes(vreg(ops[1])); n = imm(ops[2])
        for i in range(0, len(d), 2):
            A = f"(((uint64_t)c->s[{a[i+1]}] << 32) | c->s[{a[i]}])"
            if base == "vshl":
                e = f"({A} << {n})"
            elif suf == "s64":
                e = f"(uint64_t)((int64_t){A} >> {min(n, 63)})"
            else:
                e = f"({A} >> {n})" if n < 64 else "0ull"
            E(f"{{ uint64_t _r = {e}; c->s[{d[i]}] = (uint32_t)_r; c->s[{d[i+1]}] = (uint32_t)(_r >> 32); }}")
        return
    if base in ("vsli", "vsri") and suf == "64" and len(ops) == 3:
        d, a = lanes(vreg(ops[0])), lanes(vreg(ops[1])); n = imm(ops[2])
        for i in range(0, len(d), 2):
            D = f"(((uint64_t)c->s[{d[i+1]}] << 32) | c->s[{d[i]}])"
            A = f"(((uint64_t)c->s[{a[i+1]}] << 32) | c->s[{a[i]}])"
            if base == "vsli":
                mask = ((1 << 64) - 1) << n & ((1 << 64) - 1)
                e = f"(({D} & ~0x{mask:X}ull) | (({A} << {n}) & 0x{mask:X}ull))"
            else:
                mask = ((1 << 64) - 1) >> n
                e = f"(({D} & ~0x{mask:X}ull) | (({A} >> {n}) & 0x{mask:X}ull))"
            E(f"{{ uint64_t _r = {e}; c->s[{d[i]}] = (uint32_t)_r; c->s[{d[i+1]}] = (uint32_t)(_r >> 32); }}")
        return
    if base in ("vld1", "vst1", "vld2", "vst2"):
        m = re.match(r"^\{([^}]*)\},\s*(\[[^\]]*\])(!?)(?:,\s*(\S+))?$", ", ".join(ops))
        if not m:
            raise Unsupported(f"{base} {ops}")
        rl = [x.strip() for x in m.group(1).split(",")]
        mm = re.match(r"^\[(\w+)(?::\d+)?\]$", m.group(2))
        rn = reg(mm.group(1))
        def post(nbytes):
            if m.group(3):
                E(f"  {R(rn)} = _b + {nbytes}u;")
            elif m.group(4):
                E(f"  {R(rn)} = _b + {R(reg(m.group(4)))};")
        es = suf.split(".")[-1] if suf else "32"
        if es == "32" and all(x.endswith("[]") for x in rl) and base == "vld1":
            # vld1.32 {dN[]} : muat 1 elemen, duplikasi ke semua lane
            E(f"{{ uint32_t _b = {R(rn)}; uint32_t _v = LD32(_b);")
            for x in rl:
                n = int(x[1:-2]); E(f"  c->s[{2*n}] = _v; c->s[{2*n+1}] = _v;")
            post(4); E("}"); return
        if es in ("8", "16") and all(re.match(r"^d\d+\[\d\]$", x) for x in rl):
            # vld1/vst1.8/.16 {dN[k],...}: satu elemen 8/16-bit per register
            E(f"{{ uint32_t _b = {R(rn)};")
            nb = int(es) // 8
            for i, x in enumerate(rl):
                k, n, lane = vreg(x)
                w, sh = 2 * n + (lane * nb) // 4, ((lane * nb) % 4) * 8
                mask = (1 << (8 * nb)) - 1
                if base == "vst1":
                    E(f"  ST{8 * nb}(_b + {nb * i}u, c->s[{w}] >> {sh});")
                elif base == "vld1":
                    E(f"  c->s[{w}] = (c->s[{w}] & ~0x{mask << sh:X}u) | ((uint32_t)LD{8 * nb}(_b + {nb * i}u) << {sh});")
                else:
                    raise Unsupported(f"{base} lane")
            post(nb * len(rl)); E("}"); return
        if es == "32" and all(re.match(r"^d\d+\[\d\]$", x) for x in rl):
            # vld1/vst1.32 {dN[k],...} : satu elemen per register
            E(f"{{ uint32_t _b = {R(rn)};")
            for i, x in enumerate(rl):
                k, n, lane = vreg(x)
                if base == "vst1":
                    E(f"  ST32(_b + {4*i}u, c->s[{2*n+lane}]);")
                elif base == "vld1":
                    E(f"  c->s[{2*n+lane}] = LD32(_b + {4*i}u);")
                else:
                    raise Unsupported(f"{base} lane")
            post(4 * len(rl)); E("}"); return
        regs = [vreg(x) for x in rl]
        if base in ("vld2", "vst2") and es == "32" and all(r[2] is None and r[0] == "d" for r in regs) and len(regs) in (2, 4):
            # vld2.32 {dA,dB(,dC,dD)} : de-interleave pasangan elemen 32-bit
            words = []
            for k, n, _ in regs:
                words += [2 * n, 2 * n + 1]
            half = len(words) // 2
            # urutan memori: e0.a e0.b e1.a e1.b ... ; struktur A = regs[0..n/2), B = regs[n/2..)
            A = words[:half] if len(regs) == 4 else words[:2]
            B = words[half:] if len(regs) == 4 else words[2:]
            E(f"{{ uint32_t _b = {R(rn)};")
            for i in range(len(A)):
                if base == "vld2":
                    E(f"  c->s[{A[i]}] = LD32(_b + {8*i}u); c->s[{B[i]}] = LD32(_b + {8*i+4}u);")
                else:
                    E(f"  ST32(_b + {8*i}u, c->s[{A[i]}]); ST32(_b + {8*i+4}u, c->s[{B[i]}]);")
            post(4 * len(words)); E("}"); return
        if base in ("vld2", "vst2") and es == "16" and len(regs) == 2 and all(r[2] is None and r[0] == "d" for r in regs):
            a, b = regs[0][1], regs[1][1]
            E(f"{{ uint32_t _b = {R(rn)}; uint64_t _a = DU({a}), _c = DU({b});")
            if base == "vst2":
                for i in range(4):
                    E(f"  ST16(_b + {4*i}u, (uint32_t)(_a >> {16*i})); ST16(_b + {4*i+2}u, (uint32_t)(_c >> {16*i}));")
            else:
                E("  _a = 0; _c = 0;")
                for i in range(4):
                    E(f"  _a |= (uint64_t)LD16(_b + {4*i}u) << {16*i}; _c |= (uint64_t)LD16(_b + {4*i+2}u) << {16*i};")
                E(f"  SETDU({a}, _a); SETDU({b}, _c);")
            post(16); E("}"); return
        if any(r[2] is not None for r in regs) or base in ("vld2", "vst2"):
            raise Unsupported(f"{base} lane/interleave")
        words = []
        for k, n, _ in regs:
            words += lanes((k, n, None))
        E(f"{{ uint32_t _b = {R(rn)};")
        for i, w in enumerate(words):
            E(f"  ST32(_b + {4*i}u, c->s[{w}]);" if base == "vst1" else f"  c->s[{w}] = LD32(_b + {4*i}u);")
        if m.group(3):
            E(f"  {R(rn)} = _b + {4*len(words)}u;")
        elif m.group(4):
            E(f"  {R(rn)} = _b + {R(reg(m.group(4)))};")
        E("}"); return
    if base == "vmov" and suf == "32" and "[" in ops[0]:
        k, n, lane = vreg(ops[0]); E(f"c->s[{2*n+lane}] = {R(reg(ops[1]))};"); return
    if base == "vmov" and suf == "32" and "[" in ops[1]:
        k, n, lane = vreg(ops[1]); E(f"{R(reg(ops[0]))} = c->s[{2*n+lane}];"); return
    if base == "vmov" and suf in ("f32",) and len(ops) == 2 and ops[0][0] in "dq" and ops[1].startswith("#"):
        d = lanes(vreg(ops[0]))
        for w in d:
            E(f"SETSF({w}, {fimm(ops[1])!r}f);")
        return
    raise Unsupported(f"{base}.{suf} {', '.join(ops)}")

# ------------------------------------------------------------------ branch
def branch(fn, addr, nxt, base, cond, ops, L):
    E = L.append
    ctx = fn.ctx
    cc = COND_C.get(cond or "al", "1")
    def tgt(o):
        m = re.match(r"^0x([0-9a-f]+)", o.strip())
        if not m:
            raise Unsupported(f"target {o}")
        return int(m.group(1), 16)
    if base in ("cbz", "cbnz"):
        t = tgt(ops[1])
        fn.labels.add(t)
        E(f"if ({R(reg(ops[0]))} {'==' if base == 'cbz' else '!='} 0) goto L_{t:08X};")
        return ("cond", L, [t])
    if base == "b":
        t = tgt(ops[0])
        if fn.start <= t < fn.end:
            fn.labels.add(t)
            if cc == "1":
                E(f"goto L_{t:08X};")
                return ("jmp", L, [t])
            E(f"if ({cc}) goto L_{t:08X};")
            return ("cond", L, [t])
        # tail call ke fungsi lain
        call = ctx.call_expr(t, addr)
        if cc == "1":
            E(f"{call} return;")
            return ("ret", L)
        E(f"if ({cc}) {{ {call} return; }}")
        return ("seq", L)
    if base == "bl" or (base == "blx" and ops[0].startswith("0x")):
        t = tgt(ops[0])
        E(f"c->r[14] = {u32(nxt | 1)};")
        if t in ctx.setjmp_fns:
            # titik simpan konteks fiber: setjmp di frame fungsi ini (dilanjutkan oleh restore → longjmp)
            ctx.extern_fns.add(t & ~1)
            E(f"if (setjmp(*fiber_save_slot(c))) {{ /* dilanjutkan dari restore konteks */ }} else f_{t & ~1:08X}(c);")
            return ("call", L)
        E(ctx.call_expr(t, addr))
        if t in ctx.imps and ctx.imps[t][2] in NORETURN_IMPS:
            E(f"NORETURN(0x{nxt:08X}u);")
            return ("ret", L)
        return ("call", L)
    if base == "blx":
        r = reg(ops[0])
        E(f"{{ uint32_t _t = {R(r)}; c->r[14] = {u32(nxt | 1)}; call_indirect(c, _t); }}")
        return ("seq", L)
    if base == "bx":
        r = reg(ops[0])
        pre = f"if ({cc}) " if cc != "1" else ""
        if r == 14:
            E(f"{pre}RETURN();")
        else:
            E(f"{pre}{{ call_indirect(c, {R(r)}); return; }}")
        return ("ret" if cc == "1" else "seq", L)
    raise Unsupported(base)

# ------------------------------------------------------------------ konteks global
NORETURN_IMPS = {"__stack_chk_fail", "abort", "exit", "_Exit", "sceKernelExitProcess", "sceKernelExitDeleteThread",
                 "sceKernelExitThread", "__cxa_throw", "__cxa_rethrow", "_ZSt14_Xlength_errorPKc", "_ZSt14_Xout_of_rangePKc",
                 "_ZSt13_Syserror_mapi", "_ZSt14_Throw_C_errori"}

class Ctx:
    def __init__(self, work):
        self.funcs = [l.rstrip("\n").split("\t") for l in open(os.path.join(work, "funcs.tsv"))]
        self.starts = [int(f[0], 16) for f in self.funcs]
        self.startset = set(self.starts)
        self.imps = {}
        for l in open(os.path.join(work, "imports.tsv")):
            a, lib, nid, name = l.rstrip("\n").split("\t")
            self.imps[int(a, 16)] = (lib, nid, name)
        self.modinfo = 0
        self.modname = "mod"
        for ln in open(os.path.join(work, "module.txt")):
            k, *v = ln.rstrip("\n").split("\t")
            if k == "modinfo":
                self.modinfo = int(v[0], 16)
            elif k == "name":
                self.modname = re.sub(r"\W", "_", v[0])
        elf = open(os.path.join(work, "linked.elf"), "rb").read()
        shoff, shnum = struct.unpack_from("<I", elf, 32)[0], struct.unpack_from("<H", elf, 48)[0]
        self.secs = []
        for i in range(shnum):
            nm, ty, fl, ad, of, sz = struct.unpack_from("<6I", elf, shoff + 40 * i)
            if ty == 1:
                self.secs.append((ad, elf[of:of + sz]))
        self.insns = {}
        rx = re.compile(r"^([0-9a-f]{8}):\s((?:[0-9a-f]{4} ?)+)\s*\t(\S+)(?:\t(.*?))?(?:\s+@.*)?$")
        for ln in open(os.path.join(work, "raw.s")):
            m = rx.match(ln.rstrip("\n"))
            if m:
                a = int(m.group(1), 16)
                hx = m.group(2).split()
                ops = re.sub(r"\s*<[^>]*>", "", (m.group(4) or "")).strip()
                self.insns[a] = (2 * len(hx), m.group(3), ops, ln)
        self.used_imps = set()
        self.extern_fns = set()
        self.setjmp_fns = set()
        self.work = work
        self.rx = rx
        self.parse_var_imports()

    def parse_var_imports(self):
        """Variabel import: tabel referensi berisi pasangan (tipe, offset seg0) untuk MOVW (0x2F01) / MOVT (0x3001).
        Format dibaca dari eboot (mis. var @0x813057A0: 240 | 2F01 2DF258 | 3001 2DF25C | ...).
        Setiap variabel diberi alamat guest tetap di area HLE 0x8F000000 + i*0x1000."""
        u = lambda va: struct.unpack("<I", self.rd(va, 4))[0]
        h = lambda va: struct.unpack("<H", self.rd(va, 2))[0]
        base0 = self.secs[0][0]
        mi = self.modinfo
        imp_top, imp_end = base0 + u(mi + 0x2C), base0 + u(mi + 0x30)
        self.vars, self.var_patch = [], {}
        p = imp_top
        while p < imp_end:
            size = h(p)
            nv = h(p + 8)
            if size == 0x34:
                lname, vnid, vent = u(p + 0x14), u(p + 0x24), u(p + 0x28)
            else:
                lname, vnid, vent = u(p + 0x10), u(p + 0x1C), u(p + 0x20)
            lib = self.rd(lname, 64).split(b"\0")[0].decode()
            for k in range(nv):
                nid, tab = u(vnid + 4 * k), u(vent + 4 * k)
                gaddr = f"VAR_{lib}_{nid:08X}"
                self.vars.append((lib, nid, gaddr))
                q = tab + 4
                n = 0
                while True:
                    t = u(q)
                    if t == 0x2F01 or t == 0x3001:
                        self.var_patch[base0 + u(q + 4)] = (gaddr, "lo" if t == 0x2F01 else "hi")
                        q += 8; n += 1
                    else:
                        break
            p += size

    def decode_at(self, a):
        """Dekode ulang di alamat a (sapuan linear objdump bisa tidak selaras setelah pool data)."""
        if a in self.insns:
            return self.insns[a]
        out = subprocess.run(["llvm-objdump", "-d", "--triple=thumbv7a-none-eabi", "--mcpu=cortex-a9",
                              "--mattr=+neon,+vfp3,+fp16", f"--start-address=0x{a:x}", f"--stop-address=0x{a + 4:x}",
                              os.path.join(self.work, "linked.elf")], capture_output=True, text=True).stdout
        for ln in out.splitlines():
            m = self.rx.match(ln.rstrip("\n"))
            if m and int(m.group(1), 16) == a:
                hx = m.group(2).split()
                ops = re.sub(r"\s*<[^>]*>", "", (m.group(4) or "")).strip()
                self.insns[a] = (2 * len(hx), m.group(3), ops, ln)
                return self.insns[a]
        return None

    def is_noreturn_next(self, a):
        """Alamat setelah call bukan instruksi yang dijangkau: tidak didekode atau pola pool (movs r0,r0)."""
        ins = self.insns.get(a)
        return ins is None or (ins[1] == "movs" and ins[2] == "r0, r0")

    def rd(self, va, n):
        for base, d in self.secs:
            if base <= va < base + len(d):
                return d[va - base:va - base + n]
        return b""

    def call_expr(self, t, addr):
        if t in self.imps:
            lib, nid, name = self.imps[t]
            self.used_imps.add(t)
            return f"hle_{lib}_{nid}(c); /* {name} */"
        if (t & ~1) in self.startset:
            self.extern_fns.add(t & ~1)
            return f"f_{t & ~1:08X}(c);"
        return f"call_indirect(c, {u32(t)}); /* bl ke tengah fungsi */"

# ------------------------------------------------------------------ per fungsi
def tbtable(ctx, fn, addr, mn, opstr):
    """tbb/tbh [pc, rN(, lsl #1)] → daftar target. Panjang tabel: sampai target terkecil."""
    is_h = mn.startswith("tbh")
    idx = reg(split_ops(opstr[1:-1])[1] if opstr.startswith("[") else "")
    base = addr + 4
    ents, pos = [], base
    limit = None
    while True:
        if limit is not None and pos >= limit:
            break
        raw = ctx.rd(pos, 2 if is_h else 1)
        if not raw:
            break
        e = struct.unpack("<H", raw)[0] if is_h else raw[0]
        t = base + 2 * e
        if not (fn.start <= t < fn.end):
            break
        ents.append(t)
        limit = t if limit is None else min(limit, t)
        pos += 2 if is_h else 1
        if len(ents) > 4096:
            break
    return idx, ents

def lift_fn(ctx, idx):
    s, e, _, mode = ctx.funcs[idx]
    start, end = int(s, 16), int(e, 16)
    fn = Fn(ctx, idx, start, end)
    if mode != "T":
        return None, fn
    body = {}
    work = [start]
    seen = set()
    while work:
        a = work.pop()
        prev_kind = None
        while start <= a < end and a not in seen:
            seen.add(a)
            ins = ctx.insns.get(a)
            if prev_kind == "call" and ctx.is_noreturn_next(a):
                body[a] = (2, [f"NORETURN(0x{a:08X}u);"], "ret")
                break
            if not ins:
                ins = ctx.decode_at(a)
            if not ins:
                fn.unimpl.append((a, "tidak ada dekode"))
                body[a] = (2, [f"UNIMPL(0x{a:08X}u); return;"], "ret")
                break
            size, mn, opstr, raw = ins
            try:
                base, _, cond, _ = parse_mn(mn)
                if base in ("tbb", "tbh"):
                    ri, ents = tbtable(ctx, fn, a, mn, opstr)
                    if not ents:
                        raise Unsupported("tabel tb kosong")
                    lines = [f"switch ({R(ri)}) {{"]
                    for i, t in enumerate(ents):
                        lines.append(f"  case {i}: goto L_{t:08X};")
                        fn.labels.add(t)
                    lines.append(f"  default: UNIMPL(0x{a:08X}u); return; }}")
                    body[a] = (size, lines, "ret")
                    work += ents
                    break
                r = tr(fn, a, size, mn, opstr, raw)
            except Unsupported as ex:
                fn.unimpl.append((a, f"{mn} {opstr} :: {ex}"))
                body[a] = (size, [f"UNIMPL(0x{a:08X}u); return;"], "ret")
                break
            kind, lines = r[0], r[1]
            # kondisi IT untuk instruksi non-branch
            if cond and kind in ("seq", "ret", "call") and parse_mn(mn)[0] not in ("b", "bx", "bl", "blx", "cbz", "cbnz"):
                lines = [f"if ({COND_C[cond]}) {{"] + ["  " + l for l in lines] + ["}"]
                kind = "seq"
            body[a] = (size, lines, kind)
            prev_kind = kind
            if kind in ("jmp",):
                work += r[2]
                break
            if kind == "cond":
                work += r[2]
            if kind == "ret":
                break
            a += size
    out = [f"void f_{start:08X}(CPU *c) {{"]
    for a in sorted(body):
        size, lines, kind = body[a]
        if a in fn.labels:
            out.append(f"L_{a:08X}:;")
        out += ["  " + l for l in lines]
        nxt = a + size
        if kind in ("seq", "cond", "call") and nxt not in body:
            if nxt >= end:
                # jatuh ke fungsi berikutnya (fallthrough)
                if nxt in ctx.startset:
                    out.append(f"  f_{nxt:08X}(c); return;")
                    ctx.extern_fns.add(nxt)
                else:
                    out.append(f"  UNIMPL(0x{nxt:08X}u); return;")
                    fn.unimpl.append((nxt, "fallthrough keluar fungsi"))
    for l in fn.labels:
        if l not in body:
            fn.unimpl.append((l, "label tanpa kode"))
            out.append(f"L_{l:08X}: UNIMPL(0x{l:08X}u); return;")
    out.append("}")
    return "\n".join(out), fn

def main():
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("work"); ap.add_argument("out")
    ap.add_argument("--override", default="", help="alamat hex dipisah koma: fungsi diimplementasi manual di runtime")
    ap.add_argument("--setjmp", default="", help="alamat hex fungsi simpan-konteks (pemanggilnya dibungkus setjmp)")
    ap.add_argument("--hook", default="", help="alamat hex dipisah koma: hle_cheat_hook dipanggil di awal fungsi; bukan 0 = fungsi dilewati")
    a = ap.parse_args()
    work, outd = a.work, a.out
    os.makedirs(outd, exist_ok=True)
    ctx = Ctx(work)
    overrides = {int(x, 16) for x in a.override.split(",") if x}
    ctx.setjmp_fns = {int(x, 16) for x in a.setjmp.split(",") if x}
    hooks = {int(x, 16) for x in a.hook.split(",") if x}
    hooked = set()
    mod = ctx.modname
    per = 400
    stats = collections.Counter()
    unimpl_kinds = collections.Counter()
    lifted = []
    chunk, ci = [], 0
    hdr = '#include "recomp_rt.h"\n#include "recomp_funcs.h"\n#include "recomp_vars.h"\n\n'
    def flush():
        nonlocal chunk, ci
        if chunk:
            open(os.path.join(outd, f"recomp_{mod}_{ci:03d}.c"), "w").write(hdr + "\n\n".join(chunk) + "\n")
            chunk, ci = [], ci + 1
    for i in range(len(ctx.funcs)):
        start = int(ctx.funcs[i][0], 16)
        if start in ctx.imps:
            continue
        if start in overrides:
            lifted.append(start); stats["override"] += 1
            continue
        code, fn = lift_fn(ctx, i)
        if code is None:
            stats["arm_skip"] += 1
            continue
        if start in hooks:
            head = f"void f_{start:08X}(CPU *c) {{\n"
            if not code.startswith(head):
                raise SystemExit(f"hook {start:08X}: bentuk fungsi tidak dikenal")
            code = (f"int hle_cheat_hook(CPU *c, uint32_t fn);\n{head}"
                    f"  if (hle_cheat_hook(c, 0x{start:08X}u)) return;\n{code[len(head):]}")
            hooked.add(start)
        lifted.append(fn.start)
        if fn.unimpl:
            stats["fn_partial"] += 1
            for ad, why in fn.unimpl:
                unimpl_kinds[why.split("::")[-1].strip()[:60]] += 1
        else:
            stats["fn_full"] += 1
        chunk.append(code)
        if len(chunk) == per:
            flush()
    flush()
    if hooks - hooked:
        raise SystemExit("hook tidak terpasang: " + ", ".join(f"{x:08X}" for x in sorted(hooks - hooked)))
    with open(os.path.join(outd, f"entries_{mod}.tsv"), "w") as f:
        for ad in sorted(set(lifted) | ctx.extern_fns):
            f.write(f"{ad:08X}\t{'override' if ad in overrides else 'fn'}\n")
    with open(os.path.join(outd, f"imports_{mod}.tsv"), "w") as f:
        for t in sorted(ctx.imps):
            lib, nid, name = ctx.imps[t]
            f.write(f"{t:08X}\t{lib}\t{nid}\t{name}\n")
    with open(os.path.join(outd, f"vars_{mod}.tsv"), "w") as f:
        for lib, nid, g in ctx.vars:
            f.write(f"{lib}\t{nid:08X}\n")
    with open(os.path.join(outd, f"coverage_{mod}.txt"), "w") as f:
        f.write(f"modul {mod}: variabel import {len(ctx.vars)}, referensi MOVW/MOVT ditambal {len(ctx.var_patch)}\n")
        tot = stats["fn_full"] + stats["fn_partial"]
        f.write(f"fungsi Thumb diproses: {tot}\n")
        f.write(f"  lengkap (tanpa UNIMPL): {stats['fn_full']} ({100 * stats['fn_full'] / max(tot, 1):.2f}%)\n")
        f.write(f"  parsial: {stats['fn_partial']}\n  override manual: {stats['override']}\n  ARM dilewati: {stats['arm_skip']}\n\n")
        f.write("UNIMPL terbanyak:\n")
        for k, v in unimpl_kinds.most_common(80):
            f.write(f"  {v:6d}  {k}\n")
    print(open(os.path.join(outd, f"coverage_{mod}.txt")).read())

if __name__ == "__main__":
    main()
