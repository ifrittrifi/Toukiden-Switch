#!/usr/bin/env python3
"""
recomp_link.py — menautkan beberapa modul hasil armrecomp.py (eboot + modul LLE dari sce_module).

Pemakaian:
  python recomp_link.py OUT  WORK_eboot:OUTMOD  WORK_libfiber:OUTMOD  WORK_libult:OUTMOD ...
    WORK_x  = folder vita_elf_prep.py (berisi exports.tsv, module.txt)
    OUTMOD  = folder keluaran armrecomp.py modul itu (entries_*.tsv, imports_*.tsv, vars_*.tsv)
  Urutan argumen = urutan module_start dipanggil (modul pustaka dulu, eboot terakhir).

Keluaran di OUT: recomp_funcs.h, recomp_table.c, hle_glue.c, recomp_vars.h, recomp_modules.c
Aturan:
- Import yang diekspor modul LLE lain (nama library + NID cocok) → dipanggil langsung ke fungsi hasil
  rekompilasi modul itu. Selain itu → hlen_<nama> (HLE) bila ada, kalau tidak hle_missing().
- Variabel import yang diekspor modul LLE → alamat aslinya; selain itu → area HLE 0x8F000000 + i*0x1000.
"""
import os, sys

def tsv(p):
    return [l.rstrip("\n").split("\t") for l in open(p)] if os.path.exists(p) else []

def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    mods = []
    for arg in sys.argv[2:]:
        work, od, *flags = arg.split(":")
        info = dict(l.rstrip("\n").split("\t")[:2] for l in open(os.path.join(work, "module.txt")))
        name = "".join(ch if ch.isalnum() or ch == "_" else "_" for ch in info["name"])
        mods.append(dict(work=work, out=od, name=name, info=info, flags=set(flags),
                         entries=tsv(os.path.join(od, f"entries_{name}.tsv")),
                         imports=tsv(os.path.join(od, f"imports_{name}.tsv")),
                         vars=tsv(os.path.join(od, f"vars_{name}.tsv")),
                         exports=tsv(os.path.join(work, "exports.tsv"))))
    # ekspor LLE: (lib, nid) -> alamat
    efn, evar, efallback = {}, {}, set()
    for m in mods:
        for lib, kind, nid, addr, _ in m["exports"]:
            (efn if kind == "F" else evar)[(lib, nid)] = int(addr, 16)
            if "fallback" in m["flags"]:
                efallback.add((lib, nid))
    fns = set()
    for m in mods:
        for a, _ in m["entries"]:
            fns.add(int(a, 16))
    imps = {}   # alamat stub -> (lib, nid, name)
    for m in mods:
        for a, lib, nid, name in m["imports"]:
            if name == "?":   # tidak ada di basis data NID: beri nama tetap agar bisa diisi HLE (hlen_nid_<lib>_<nid>)
                name = f"nid_{lib}_{nid}"
            imps[int(a, 16)] = (lib, nid, name)
    keys = sorted({(lib, nid, name) for lib, nid, name in imps.values()})

    with open(os.path.join(out, "recomp_funcs.h"), "w") as f:
        f.write('#pragma once\n#include "recomp_rt.h"\n')
        for a in sorted(fns):
            f.write(f"void f_{a:08X}(CPU *c);\n")
        for lib, nid, name in keys:
            f.write(f"void hle_{lib}_{nid}(CPU *c); /* {name} */\n")

    lle = hle = 0
    with open(os.path.join(out, "hle_glue.c"), "w") as f:
        f.write('#include "recomp_funcs.h"\n#include <stdio.h>\n#include <stdlib.h>\nvoid hle_missing(CPU *c, const char *lib, const char *name, uint32_t nid);\n')
        f.write('static int lle_tr = -1;\n#define LLE(n, fn) do { if (lle_tr < 0) lle_tr = getenv("SENRAN_TRACE_LLE") != NULL; if (lle_tr) fprintf(stderr, "[lle] %s(%08X %08X %08X %08X) lr=%08X\\n", n, c->r[0], c->r[1], c->r[2], c->r[3], c->r[14]); fn(c); if (lle_tr) fprintf(stderr, "[lle] %s -> %08X\\n", n, c->r[0]); } while (0)\n\n')
        names = sorted({n for _, _, n in keys if n != "?"})
        for n in names:
            f.write(f"extern void hlen_{n}(CPU *c) __attribute__((weak));\n")
        f.write("\n")
        for lib, nid, name in keys:
            t = efn.get((lib, nid))
            if t is not None and (lib, nid) in efallback and name != "?":
                # modul cadangan (mis. SceLibc): HLE dulu bila ada, selain itu kode asli modul
                f.write(f"void hle_{lib}_{nid}(CPU *c) {{ if (hlen_{name}) hlen_{name}(c); else f_{t & ~1:08X}(c); }}  /* HLE/LLE {name} */\n"); lle += 1
            elif t is not None:
                f.write(f'void hle_{lib}_{nid}(CPU *c) {{ LLE("{name}", f_{t & ~1:08X}); }}  /* LLE */\n'); lle += 1
            elif name != "?":
                f.write(f'void hle_{lib}_{nid}(CPU *c) {{ if (hlen_{name}) hlen_{name}(c); else hle_missing(c, "{lib}", "{name}", 0x{nid}u); }}\n'); hle += 1
            else:
                f.write(f'void hle_{lib}_{nid}(CPU *c) {{ hle_missing(c, "{lib}", "?", 0x{nid}u); }}\n'); hle += 1

    with open(os.path.join(out, "recomp_table.c"), "w") as f:
        f.write('#include "recomp_funcs.h"\n\nconst RecompEntry recomp_table[] = {\n')
        ents = [(a, f"f_{a:08X}") for a in fns] + [(a, f"hle_{lib}_{nid}") for a, (lib, nid, _) in imps.items()]
        for a, n in sorted(ents):
            f.write(f"  {{0x{a:08X}u, {n}}},\n")
        f.write("};\nconst unsigned recomp_table_count = sizeof(recomp_table) / sizeof(recomp_table[0]);\n")

    vkeys = sorted({(lib, nid) for m in mods for lib, nid in m["vars"]})
    with open(os.path.join(out, "recomp_vars.h"), "w") as f:
        f.write("#pragma once\n/* alamat guest variabel import: ekspor modul LLE, atau area HLE 0x8F000000 */\n")
        # alamat sce_process_param eboot (ekspor variabel NID 70FBA1E7), berbeda tiap versi game
        params = [addr for m in mods[-1:] for _, kind, nid, addr, _ in m["exports"]
                  if kind == "V" and nid == "70FBA1E7"]
        if len(params) != 1:
            raise SystemExit("eboot: ekspor sce_process_param tidak ditemukan")
        f.write(f"#define RECOMP_EBOOT_PROCESS_PARAM 0x{params[0]}u\n")
        i = 0
        for lib, nid in vkeys:
            a = evar.get((lib, nid))
            # kecuali _Ctype/_Touptab: tabel konstan di data libc, sah tanpa module_start (dipakai Toukiden)
            if (lib, nid) in efallback and nid not in ("3CE6109D", "36878958"):
                a = None   # variabel modul cadangan (libc tanpa module_start) tetap di area HLE
            if a is None:
                a = 0x8F000000 + 0x1000 * i; i += 1
                f.write(f"#define VAR_{lib}_{nid} 0x{a:08X}u  /* HLE */\n")
            else:
                f.write(f"#define VAR_{lib}_{nid} 0x{a:08X}u  /* LLE */\n")

    with open(os.path.join(out, "recomp_modules.c"), "w") as f:
        f.write('#include "recomp_funcs.h"\n#include "recomp_modules.h"\n\nconst RecompModule recomp_modules[] = {\n')
        for m in mods:
            ms = m["info"].get("module_start", "-") if "nostart" not in m["flags"] else "-"
            segs = [l.rstrip("\n").split("\t") for l in open(os.path.join(m["work"], "module.txt")) if l.startswith("seg")]
            f.write(f'  {{"{m["name"]}", {"f_%08X" % (int(ms, 16) & ~1) if ms != "-" else "0"}, "{m["info"].get("file", m["name"] + ".elf")}", 0x{int(segs[0][1], 16):08X}u}},\n')
        f.write("};\nconst unsigned recomp_module_count = sizeof(recomp_modules) / sizeof(recomp_modules[0]);\n")
    with open(os.path.join(out, "recomp_modules.h"), "w") as f:
        f.write('#pragma once\n#include "recomp_rt.h"\ntypedef struct { const char *name; RecompFn start; const char *image; uint32_t seg0_vaddr; } RecompModule;\n'
                'extern const RecompModule recomp_modules[];\nextern const unsigned recomp_module_count;\n')
    print(f"modul: {', '.join(m['name'] for m in mods)}; fungsi {len(fns)}; import {len(keys)} (LLE {lle}, HLE {hle}); variabel {len(vkeys)}")

if __name__ == "__main__":
    main()
