#!/usr/bin/env python3
"""
vita_elf_prep.py — Siapkan ELF Vita (ET_SCE_RELEXEC, plain) untuk disassembly.

1. Terapkan relokasi PT_SCE_RELA (format 0 long / format 1 short) ke image segmen,
   dengan basis = vaddr segmen di ELF.
2. Daftar fungsi dari tabel .ARM.exidx (prel31).
3. Daftar referensi (xref) dari relokasi: lokasi → alamat tujuan.
4. Tulis ELF baru dengan section header + simbol fungsi agar llvm-objdump bisa disassemble.

Output (folder OUT, tetap lokal — berisi kode game, jangan di-commit):
  linked.elf     ELF dengan section .text/.data + .symtab
  funcs.tsv      start  end  exidx_word2
  xrefs.tsv      lokasi  tipe_reloc  tujuan
  imports.tsv    alamat_stub  library  nid  nama
  stats.txt      ringkasan
Pemakaian: python vita_elf_prep.py eboot.elf OUT [--nid-db vita-headers/db]
"""
import os, re, struct, sys

def u16(b, o): return struct.unpack_from("<H", b, o)[0]
def u32(b, o): return struct.unpack_from("<I", b, o)[0]

R_NAMES = {0: "NONE", 2: "ABS32", 3: "REL32", 10: "THM_CALL", 28: "CALL", 29: "JUMP24", 30: "THM_JUMP24",
           38: "TARGET1", 40: "V4BX", 41: "TARGET2", 42: "PREL31", 43: "MOVW_ABS_NC", 44: "MOVT_ABS",
           47: "THM_MOVW_ABS_NC", 48: "THM_MOVT_ABS"}

def put_movw_arm(img, o, v):
    ins = u32(img, o)
    ins = (ins & 0xFFF0F000) | ((v & 0xF000) << 4) | (v & 0x0FFF)
    struct.pack_into("<I", img, o, ins)

def put_movw_thm(img, o, v):
    hi, lo = u16(img, o), u16(img, o + 2)
    imm4, i, imm3, imm8 = (v >> 12) & 0xF, (v >> 11) & 1, (v >> 8) & 7, v & 0xFF
    hi = (hi & 0xFBF0) | (i << 10) | imm4
    lo = (lo & 0x8F00) | (imm3 << 12) | imm8
    struct.pack_into("<HH", img, o, hi, lo)

def load_niddb(d):
    db = {}
    rx = re.compile(r"^\s+([A-Za-z_]\w*):\s*(0x[0-9A-Fa-f]{8})\s*$")
    for r, _, fs in os.walk(d):
        for fn in fs:
            if fn.endswith((".yml", ".yaml")):
                for ln in open(os.path.join(r, fn), encoding="utf-8", errors="replace"):
                    m = rx.match(ln)
                    if m:
                        db.setdefault(int(m.group(2), 16), m.group(1))
    return db

def main():
    src, out = sys.argv[1], sys.argv[2]
    niddb = {}
    if "--nid-db" in sys.argv:
        niddb = load_niddb(sys.argv[sys.argv.index("--nid-db") + 1])
    os.makedirs(out, exist_ok=True)
    b = open(src, "rb").read()
    e_type, e_mach, _, e_entry, e_phoff = struct.unpack_from("<HHIII", b, 16)
    e_phnum = u16(b, 44)
    ph = [dict(zip(("type", "offset", "vaddr", "paddr", "filesz", "memsz", "flags", "align"),
                   struct.unpack_from("<8I", b, e_phoff + i * 32))) for i in range(e_phnum)]
    loads = [p for p in ph if p["type"] == 1]
    imgs = [bytearray(b[p["offset"]:p["offset"] + p["filesz"]]) + bytearray(p["memsz"] - p["filesz"]) for p in loads]
    segva = [p["vaddr"] for p in loads]

    def loc(va):
        for i, p in enumerate(loads):
            if p["vaddr"] <= va < p["vaddr"] + p["memsz"]:
                return i, va - p["vaddr"]
        return None

    # ---------------- relokasi
    xrefs, stat, already = [], {}, [0, 0]
    def apply(code, P, V):
        stat[code] = stat.get(code, 0) + 1
        L = loc(P)
        if L is None:
            return
        si, o = L
        img = imgs[si]
        if o >= len(img) - 3:
            return
        if code in (2, 38):
            already[0 if u32(img, o) == (V & 0xFFFFFFFF) else 1] += 1
            struct.pack_into("<I", img, o, V & 0xFFFFFFFF)
        elif code == 3:
            struct.pack_into("<I", img, o, (V - P) & 0xFFFFFFFF)
        elif code == 43:
            put_movw_arm(img, o, V & 0xFFFF)
        elif code == 44:
            put_movw_arm(img, o, (V >> 16) & 0xFFFF)
        elif code == 47:
            put_movw_thm(img, o, V & 0xFFFF)
        elif code == 48:
            put_movw_thm(img, o, (V >> 16) & 0xFFFF)
        xrefs.append((P, code, V & 0xFFFFFFFF))

    for p in ph:
        if p["type"] != 0x60000000:
            continue
        d = b[p["offset"]:p["offset"] + p["filesz"]]
        o = 0
        while o < len(d):
            w0 = u32(d, o)
            fmt = w0 & 0xF
            symseg = (w0 >> 4) & 0xF
            code = (w0 >> 8) & 0xFF
            datseg = (w0 >> 16) & 0xF
            if fmt == 1:
                w1 = u32(d, o + 4)
                # terverifikasi pada eboot PCSE00787: offset_hi 10 bit, addend 22 bit
                off = ((w0 >> 20) & 0xFFF) | ((w1 & 0x3FF) << 12)
                add = w1 >> 10
                o += 8
                S = segva[symseg] if symseg < len(segva) else 0
                apply(code, segva[datseg] + off, S + add)
            elif fmt == 0:
                code2 = (w0 >> 20) & 0xFF
                dist2 = (w0 >> 28) & 0xF
                add, off = u32(d, o + 4), u32(d, o + 8)
                o += 12
                S = segva[symseg] if symseg < len(segva) else 0
                P = segva[datseg] + off
                apply(code, P, S + add)
                if code2:
                    apply(code2, P + dist2 * 2, S + add)
            else:
                raise SystemExit(f"format relokasi {fmt} belum didukung @0x{o:X}")

    # ---------------- modinfo / exidx
    seg0 = loads[0]
    mi = (e_entry & 0x3FFFFFFF)
    m = imgs[e_entry >> 30]
    exidx_top, exidx_end = u32(m, mi + 0x4C), u32(m, mi + 0x50)
    imp_top, imp_end = u32(m, mi + 0x2C), u32(m, mi + 0x30)
    funcs = []
    for o in range(exidx_top, exidx_end, 8):
        w = u32(imgs[0], o)
        rel = w & 0x7FFFFFFF
        if rel & 0x40000000:
            rel -= 0x80000000
        start = (seg0["vaddr"] + o + rel) & 0xFFFFFFFF
        funcs.append([start & ~1, None, u32(imgs[0], o + 4), start & 1])
    code_end = seg0["vaddr"] + exidx_top  # exidx berada setelah kode
    for i, f in enumerate(funcs):
        f[1] = funcs[i + 1][0] if i + 1 < len(funcs) else code_end

    # ---------------- stub import
    imports = []
    p = imp_top
    while p < imp_end:
        size = u16(imgs[0], p)
        if size == 0x34:
            nf = u16(imgs[0], p + 6); lnid, lname = u32(imgs[0], p + 0x10), u32(imgs[0], p + 0x14)
            fnid, fent = u32(imgs[0], p + 0x1C), u32(imgs[0], p + 0x20)
        elif size == 0x24:
            nf = u16(imgs[0], p + 6); lnid, lname = u32(imgs[0], p + 0x0C), u32(imgs[0], p + 0x10)
            fnid, fent = u32(imgs[0], p + 0x14), u32(imgs[0], p + 0x18)
        else:
            break
        si, lo = loc(lname)
        name = bytes(imgs[si][lo:imgs[si].index(0, lo)]).decode()
        for k in range(nf):
            s1, o1 = loc(fnid + 4 * k); s2, o2 = loc(fent + 4 * k)
            nid, ent = u32(imgs[s1], o1), u32(imgs[s2], o2)
            imports.append((ent, name, nid, niddb.get(nid, "?")))
        p += size

    # ---------------- export (fungsi & variabel) — dipakai untuk menautkan import modul lain
    exports = []
    exp_top, exp_end = u32(m, mi + 0x24), u32(m, mi + 0x28)
    p = exp_top
    while p < exp_end:
        size = imgs[0][p]
        if not size:
            break
        nf, nv = u16(imgs[0], p + 6), u16(imgs[0], p + 8)
        lnid, lname, nidt, entt = u32(imgs[0], p + 0x10), u32(imgs[0], p + 0x14), u32(imgs[0], p + 0x18), u32(imgs[0], p + 0x1C)
        name = "NONAME"
        if lname:
            si, lo = loc(lname); name = bytes(imgs[si][lo:imgs[si].index(0, lo)]).decode()
        for k in range(nf + nv):
            s1, o1 = loc(nidt + 4 * k); s2, o2 = loc(entt + 4 * k)
            exports.append((name, "F" if k < nf else "V", u32(imgs[s1], o1), u32(imgs[s2], o2)))
        p += size
    mname = bytes(m[mi + 4:mi + 31]).split(b"\0")[0].decode()
    with open(os.path.join(out, "module.txt"), "w") as f:
        # nama file runtime: nama dump tanpa awalan alamat "0x...-0x..._" dan tanpa "app0:" (mis. libc.elf, eboot.elf)
        base = os.path.basename(src)
        base = re.sub(r"^0x[0-9A-Fa-f]+-0x[0-9A-Fa-f]+_", "", base).replace("app0:", "")
        if not base.endswith(".elf"):
            base = os.path.splitext(base)[0] + ".elf"
        f.write(f"name\t{mname}\nfile\t{base}\nmodinfo\t{loads[e_entry >> 30]['vaddr'] + mi:08X}\n")
        f.write(f"module_start\t{seg0['vaddr'] + u32(m, mi + 0x44):08X}\n" if u32(m, mi + 0x44) != 0xFFFFFFFF else "module_start\t-\n")
        f.write(f"module_stop\t{seg0['vaddr'] + u32(m, mi + 0x48):08X}\n" if u32(m, mi + 0x48) != 0xFFFFFFFF else "module_stop\t-\n")
        for i, p_ in enumerate(loads):
            f.write(f"seg{i}\t{p_['vaddr']:08X}\t{p_['filesz']:X}\t{p_['memsz']:X}\n")
    with open(os.path.join(out, "exports.tsv"), "w") as f:
        for lib, kind, nid, addr in exports:
            f.write(f"{lib}\t{kind}\t{nid:08X}\t{addr:08X}\t{niddb.get(nid, '?')}\n")

    # ---------------- tulis ELF untuk objdump
    # simbol: fungsi (thumb bit dari analisis sederhana tidak tersedia; pakai mapping symbol $t
    # karena SNC Vita menghasilkan Thumb-2; stub import ditandai $a jika ARM)
    impset = {e: (n, nm) for e, n, _, nm in imports}
    # buang entri exidx yang tumpang tindih dengan stub import (stub diberi simbol sendiri)
    strtab = bytearray(b"\x00")
    syms = [struct.pack("<IIIBBH", 0, 0, 0, 0, 0, 0)]
    def addsym(name, val, sec, typ=2, size=0):
        no = len(strtab); strtab.extend(name.encode() + b"\x00")
        syms.append(struct.pack("<IIIBBH", no, val, size, (0 << 4) | typ, 0, sec))
    # $t di awal setiap fungsi, $a di stub import (stub Vita = ARM? verifikasi via pola)
    stub_arm = 0
    for e, (lib, nm) in impset.items():
        si, o = loc(e)
        w = u32(imgs[si], o)
        if u32(imgs[si], o + 4) == 0xE12FFF1E:  # stub ARM: mvn r0,#0 ; bx lr (placeholder, diisi loader)
            stub_arm += 1
    for f in funcs:
        if f[0] in impset:
            continue
        addsym("$t" if f[3] else "$a", f[0], 1, 0)
        addsym(f"fn_{f[0]:08X}", f[0] | f[3], 1, 2, f[1] - f[0])
    for e, (lib, nm) in impset.items():
        addsym("$a" if stub_arm else "$t", e, 1, 0)
        addsym(f"imp_{lib}_{nm}", e, 1, 2, 16)

    text = bytes(imgs[0][:exidx_top])  # kode sampai exidx
    rodata = bytes(imgs[0][exidx_top:seg0["filesz"]])
    data = bytes(imgs[1][:loads[1]["filesz"]])
    shstr = b"\x00.text\x00.rodata\x00.data\x00.symtab\x00.strtab\x00.shstrtab\x00"
    def nm(s): return shstr.index(s.encode() + b"\x00")
    body = bytearray(b"\x00" * 0x34)
    def align(n):
        while len(body) % n: body.append(0)
    align(16); t_off = len(body); body += text
    align(16); r_off = len(body); body += rodata
    align(16); d_off = len(body); body += data
    align(4); sy_off = len(body); body += b"".join(syms)
    st_off = len(body); body += strtab
    sh_off_str = len(body); body += shstr
    align(4); sh_off = len(body)
    sh = [b"\x00" * 40,
          struct.pack("<10I", nm(".text"), 1, 6, seg0["vaddr"], t_off, len(text), 0, 0, 16, 0),
          struct.pack("<10I", nm(".rodata"), 1, 2, seg0["vaddr"] + exidx_top, r_off, len(rodata), 0, 0, 4, 0),
          struct.pack("<10I", nm(".data"), 1, 3, loads[1]["vaddr"], d_off, len(data), 0, 0, 16, 0),
          struct.pack("<10I", nm(".symtab"), 2, 0, 0, sy_off, len(syms) * 16, 5, 1, 4, 16),
          struct.pack("<10I", nm(".strtab"), 3, 0, 0, st_off, len(strtab), 0, 0, 1, 0),
          struct.pack("<10I", nm(".shstrtab"), 3, 0, 0, sh_off_str, len(shstr), 0, 0, 1, 0)]
    body += b"".join(sh)
    hdr = b"\x7fELF\x01\x01\x01" + b"\x00" * 9 + struct.pack("<HHIIIIIHHHHHH", 2, 0x28, 1, 0, 0, sh_off,
                                                              0x05000000, 0x34, 0, 0, 40, len(sh), 6)
    body[0:0x34] = hdr
    open(os.path.join(out, "linked.elf"), "wb").write(body)

    with open(os.path.join(out, "funcs.tsv"), "w") as f:
        for s, e, w, t in funcs:
            f.write(f"{s:08X}\t{e:08X}\t{w:08X}\t{'T' if t else 'A'}\n")
    with open(os.path.join(out, "xrefs.tsv"), "w") as f:
        for P, c, V in xrefs:
            f.write(f"{P:08X}\t{R_NAMES.get(c, c)}\t{V:08X}\n")
    with open(os.path.join(out, "imports.tsv"), "w") as f:
        for e, lib, nid, n in sorted(imports):
            f.write(f"{e:08X}\t{lib}\t{nid:08X}\t{n}\n")
    with open(os.path.join(out, "stats.txt"), "w") as f:
        f.write(f"segmen: {[hex(v) for v in segva]}\n")
        f.write(f"relokasi per tipe: { {R_NAMES.get(k, k): v for k, v in sorted(stat.items())} }\n")
        f.write(f"ABS32/TARGET1 nilai sudah sama sebelum diterapkan: {already[0]}, berbeda: {already[1]}\n")
        f.write(f"fungsi (exidx): {len(funcs)}; kode 0x{seg0['vaddr']:08X}-0x{code_end:08X}\n")
        f.write(f"stub import: {len(imports)} (pola ARM movw: {stub_arm})\n")
    print(open(os.path.join(out, "stats.txt")).read())

if __name__ == "__main__":
    main()
