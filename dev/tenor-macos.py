#!/usr/bin/env python3
"""tenor-macos.py: builds a Tenor program for macOS (arm64 or x86_64) from Linux, from the C that tenorc emits.

    tenor-macos.py build --target TARGET --output FILE [--opt 0|1|2|3] [--stub-fail SYMBOL=MESSAGE]...
                         -- TENORC-ARGUMENTS...

    --opt N: -ON for the C of the program in place of what tenorc gives (-O0 with --fast); the runtime keeps
             its own (-O2). tenorc --fast splits a large program in units compiled at once (tine: about 2
             minutes at -O2); a small one stays one unit.

    TARGET: macos-arm64 (Apple Silicon, native), macos-x86_64 (Intel; Rosetta 2 on Apple Silicon),
            linux-x86_64, linux-arm64: the same rewritten C for Linux, to run it here (linux-arm64: static,
            under qemu-aarch64): the test of the rewrites and of the runtime on arm64.

tenorc compiles as usual with its C backend (give it --fast: -O0, a precompiled runtime, no line tables
derived from the objects), in a TMPDIR of its own (a fresh extraction of its runtime), with this script as
its C compiler (--cc). Each C file that tenorc emits for the program is rewritten here, then compiled for
the target with zig cc (the host compiler for linux-x86_64); the link that tenorc asks for is adapted. The
configuration of the program (the -D, the runtime units, the native archives, the order of the link) stays
the one tenorc chooses: nothing depends on the program.

Rewrites of the C of the program (the runtime of tenorc is written for macOS already; tn_lines.c too):
- the symbols of the native functions (asm labels of the declarations): the _ of Mach-O (__APPLE__);
- the table of the functions tn_gen_fns, ELF assembly whose rows hold fn - . (Mach-O cannot assemble it for
  a function of another unit): on macOS the rows hold 0, and a constructor writes the offsets before main
  (also on Linux under TN_MACOS_TABLE_TEST, defined for the linux targets: the test of that form);
- the declarations of the native callbacks (tn_cb_N) that a unit uses and another defines;
- the main function calls tn_prepare_exclusive_process_children, as the main of the LLVM backend does (the C
  backend omits it): without a pidfd (Linux only), the runtime waits for a child process by its number only
  when the program owns its children, else Process.waitFor throws "process exit status cannot be proved".
Any other top-level assembly not written for macOS stops the build. TENOR_MACOS_PROCESS_TEST=1 hides
pidfd_open on Linux (the waits of macOS, to test them there).

Additions:
- macOS: macos-compat.h before each unit (getrandom, MAP_FIXED_NOREPLACE);
- arm64: the entries of the virtual threads without virtual threads (TN_VT_SUPPORTED is x86_64 only in the
  runtime; the definitions it gives to wasm32), and no -march;
- a native archive built for another system or processor (ELF x86-64 for macOS or arm64) cannot be linked:
  the functions the program takes from it become stubs that return 0 (--stub-fail SYMBOL=MESSAGE: the
  message on stderr and exit status 1 instead).
"""
import json
import os
import re
import shutil
import subprocess
import sys

TARGETS = {
    "macos-arm64": ["zig", "cc", "-target", "aarch64-macos.11.0"],
    "macos-x86_64": ["zig", "cc", "-target", "x86_64-macos.11.0"],
    "linux-arm64": ["zig", "cc", "-target", "aarch64-linux-musl"],
    "linux-x86_64": None,  # the host compiler (TENOR_MACOS_HOST_CC, default clang)
}

COMPAT_H = r"""/* tenor-macos.py: what the Tenor runtime takes from Linux, as macOS spells it. */
#ifdef __APPLE__
#include <sys/types.h>
#include <sys/mman.h>
#include <sys/random.h>
#ifndef MAP_FIXED_NOREPLACE
/* Without MAP_FIXED the address is a hint; the runtime checks that it got that address. */
#define MAP_FIXED_NOREPLACE 0
#endif
static inline ssize_t tn_macos_getrandom(void *buf, size_t n, unsigned flags) {
    (void)flags;
    if (n > 256) n = 256; /* getentropy: 256 bytes at most per call; the callers loop */
    return getentropy(buf, n) == 0 ? (ssize_t)n : -1;
}
#define getrandom tn_macos_getrandom
#endif
#if defined(__APPLE__) || defined(TN_MACOS_PAGE_TEST)
#include <errno.h>
#include <stdint.h>
#include <sys/mman.h>
#include <unistd.h>
/* The runtime aligns its heap on 4 KiB (the heap starts 4096 bytes after its base); Apple Silicon has 16 KiB
 * pages, and mprotect refuses an address that is not aligned on a page ("memory commit refused"). A range
 * made readable and writable grows to whole pages (more of the reservation becomes accessible); a range made
 * read-only or inaccessible shrinks to the whole pages it contains (a neighbor never loses a right).
 * TN_MACOS_PAGE_TEST: the same on Linux with 16 KiB, to test it there. */
static inline int tn_macos_mprotect(void *addr, size_t len, int prot) {
#ifdef TN_MACOS_PAGE_TEST
    uintptr_t page = 16384;
#else
    uintptr_t page = (uintptr_t)getpagesize();
#endif
    uintptr_t a = (uintptr_t)addr, b = a + len;
    if (prot & PROT_WRITE) {
        a &= ~(page - 1);
        b = (b + page - 1) & ~(page - 1);
    } else {
        a = (a + page - 1) & ~(page - 1);
        b &= ~(page - 1);
        if (b <= a) return 0;
    }
    return mprotect((void *)a, (size_t)(b - a), prot);
}
#define mprotect tn_macos_mprotect
/* After MADV_DONTNEED the runtime takes the pages for zero (Linux); macOS keeps their content. A refusal
 * keeps the block dirty and committed, a case the runtime handles. */
static inline int tn_macos_madvise(void *addr, size_t len, int advice) {
    if (advice == MADV_DONTNEED) {
        errno = EINVAL;
        return -1;
    }
    return madvise(addr, len, advice);
}
#define madvise tn_macos_madvise
#endif
#ifdef TN_MACOS_PROCESS_TEST
/* Linux without pidfd_open, as macOS: the runtime waits for its children by their number. */
#include <errno.h>
#include <unistd.h>
#include <sys/syscall.h>
#define syscall(n, ...) ((n) == SYS_pidfd_open ? (errno = ENOSYS, -1L) : syscall(n, ##__VA_ARGS__))
#endif
"""

NO_VT_C = r"""/* tenor-macos.py: the entries of the virtual threads on a target without them (TN_VT_SUPPORTED is x86_64
 * only in tn_vt.inc): the definitions tn_vt.inc gives to wasm32, the other target without virtual threads. */
#include "tn_lib.h"
#if !defined(__x86_64__) && !defined(__wasm__)
void tn_vt_sys_enter(TnThread *T) { (void)T; }
void tn_vt_sys_exit(TnThread *T) { T->vtSys = 0; }
void tn_vt_preempt_point(TnThread *T) { T->vtPreempt = 0; }
int tn_stack_slow(TnThread *T) { (void)T; return 1; /* a system thread: its limit is never raised */ }
#endif
"""


def die(message):
    sys.stderr.write("tenor-macos: " + message + "\n")
    sys.exit(1)


# ---------------------------------------------------------------- rewrite of the C of the program

SYM_MACRO = (
    "#ifndef TN_MACOS_SYM\n"
    "#ifdef __APPLE__\n#define TN_MACOS_SYM(s) \"_\" s\n#else\n#define TN_MACOS_SYM(s) s\n#endif\n"
    "#endif\n"
)
ASM_LABEL = re.compile(r'^(extern [^\n;]*?__asm__\()"([A-Za-z_][A-Za-z0-9_]*)"(\);)$', re.M)
FNS_START = ('#ifdef _WIN32\n#define TN_FN_SECTION "\\t.section .rdata,\\"dr\\"\\n"\n#define TN_FN_HIDE(f) ""\n#else\n'
             '#define TN_FN_SECTION "\\t.section .rodata,\\"a\\",@progbits\\n"\n'
             '#define TN_FN_HIDE(f) "\\t.hidden " f "\\n"\n#endif\n'
             '__asm__(TN_FN_SECTION "\\t.p2align 2\\n\\t.globl tn_gen_fns\\ntn_gen_fns:\\n"\n')
FNS_END = '    "\\t.text\\n");\n'
FNS_ROW = re.compile(r'^    (?:TN_FN_HIDE\("([A-Za-z_][A-Za-z0-9_]*)"\) )?"\\t\.long ([A-Za-z_][A-Za-z0-9_]*-\.|0),([0-9]+(?:,[0-9]+)*)\\n"$')
TOP_ASM = re.compile(r'^__asm__\s*\(', re.M)


def local_includes(text, folder, seen=None):
    """The text of the headers that text includes with quotes from its own folder, recursively."""
    seen = set() if seen is None else seen
    found = []
    for name in re.findall(r'^#include "([^"/]+)"$', text, flags=re.M):
        header = os.path.join(folder, name)
        if header in seen or not os.path.isfile(header):
            continue
        seen.add(header)
        with open(header, encoding="utf-8", errors="surrogateescape") as f:
            body = f.read()
        found.append(body)
        found.append(local_includes(body, folder, seen))
    return "\n".join(found)


def rewrite_fns(src, path):
    start = src.find(FNS_START)
    if start < 0:
        if "tn_gen_fns:" in src:
            die(path + ": table tn_gen_fns in an unknown form")
        return src
    end = src.find(FNS_END, start)
    if end < 0:
        die(path + ": end of the table tn_gen_fns not found")
    end += len(FNS_END)
    rows = src[start + len(FNS_START):end - len(FNS_END)].split("\n")
    if rows and rows[-1] == "":
        rows.pop()
    apple_rows, names = [], []
    for index, line in enumerate(rows):
        m = FNS_ROW.match(line)
        if not m:
            die("%s: row %d of tn_gen_fns in an unknown form: %s" % (path, index, line[:200]))
        target, rest = m.group(2), m.group(3)
        if rest.count(",") != 3:
            die("%s: row %d of tn_gen_fns has %d values, not 5" % (path, index, rest.count(",") + 2))
        if target != "0":
            fn = target[:-2]
            if m.group(1) is not None and m.group(1) != fn:
                die("%s: row %d of tn_gen_fns hides %s but points to %s" % (path, index, m.group(1), fn))
            names.append((index, fn))
        apple_rows.append('    "\\t.long 0,%s\\n"' % rest)
    # The functions are named in C, as the unit declares them (static in a program of one unit, extern
    # when the program is split): the compiler links each name as the assembly of ELF did.
    before = src[:start]
    declared = before + local_includes(before, os.path.dirname(path))
    called = set(re.findall(r"\b([A-Za-z_][A-Za-z0-9_]*)\(", declared))
    for index, fn in names:
        if fn not in called:
            die("%s: %s (row %d of tn_gen_fns) is not declared before the table" % (path, fn, index))
    apple = ["#ifdef __APPLE__",
             '#define TN_MACOS_FNS_SECTION "__DATA,__data"',
             '#define TN_MACOS_FNS_SYM "_tn_gen_fns"',
             "#else /* TN_MACOS_TABLE_TEST: the same table in ELF, tested on Linux (--check-linux) */",
             '#define TN_MACOS_FNS_SECTION ".data"',
             '#define TN_MACOS_FNS_SYM "tn_gen_fns"',
             "#endif",
             '__asm__("\\t.section " TN_MACOS_FNS_SECTION "\\n\\t.p2align 2\\n\\t.globl " TN_MACOS_FNS_SYM "\\n" '
             'TN_MACOS_FNS_SYM ":\\n"']
    apple += apple_rows
    apple.append('    "\\t.text\\n");')
    apple.append("/* tenor-macos.py: Mach-O cannot assemble fn - . for a function of another unit; the offsets of")
    apple.append(" * the rows (TnFnRow.fn, relative to the row) are written before main. */")
    if not re.search(r'^#include "tn_lib\.h"$', declared, flags=re.M):
        die(path + ": the table tn_gen_fns without tn_lib.h (TnFnRow) before it")
    apple.append('_Static_assert(sizeof(TnFnRow) == 20 && __builtin_offsetof(TnFnRow, fn) == 0, '
                 '"rows of tn_gen_fns: int32 fn then 4 uint32");')
    # Written through a declaration of its own: tn_lib.h declares tn_gen_fns const, and the compiler drops
    # the stores made through a const declaration.
    apple.append("extern int32_t tn_macos_fn_rows[] __asm__(TN_MACOS_FNS_SYM);")
    apple.append("__attribute__((constructor(101))) static void tn_macos_fn_offsets(void) {")
    apple.append("    static const struct { uint32_t row; const char *fn; } fns[] = {")
    for index, fn in names:
        apple.append("        { %du, (const char *)(void *)&%s }," % (index, fn))
    apple.append("    };")
    apple.append("    for (uint32_t i = 0; i < sizeof fns / sizeof fns[0]; i++) {")
    apple.append("        int32_t *cell = &tn_macos_fn_rows[fns[i].row * 5u];")
    apple.append("        *cell = (int32_t)(fns[i].fn - (const char *)cell);")
    apple.append("    }")
    apple.append("}")
    original = src[start:end]
    block = ("#if defined(__APPLE__) || defined(TN_MACOS_TABLE_TEST)\n" + "\n".join(apple) + "\n#else\n"
             + original + "#endif\n")
    return src[:start] + block + src[end:]


def rewrite_callbacks(src):
    used = set(re.findall(r"&tn_cb_(\d+)\b", src))
    defined = set(re.findall(r"^[A-Za-z_][^\n;(]*\btn_cb_(\d+)\(", src, flags=re.M))
    missing = sorted(used - defined, key=int)
    if not missing:
        return src
    decls = "".join("extern void tn_cb_%s();\n" % n for n in missing)
    return "/* tenor-macos.py: native callbacks defined by another unit. */\n" + decls + src


MAIN = re.compile(r"^int main\(int argc, char \*\*argv\) \{\n    tn_prepare_(?:gui_)?standard_descriptors\(\);\n",
                  flags=re.M)


def rewrite_main(src, path):
    if not re.search(r"^int main\(", src, flags=re.M) or "tn_prepare_exclusive_process_children();" in src:
        return src
    m = MAIN.search(src)
    if not m:
        die("%s: main function of an unknown form (tn_prepare_exclusive_process_children not added)" % path)
    return src[:m.end()] + "    tn_prepare_exclusive_process_children(); /* tenor-macos.py */\n" + src[m.end():]


def rewrite_unit(path):
    with open(path, encoding="utf-8", errors="surrogateescape") as f:
        src = f.read()
    if "TN_MACOS_SYM" in src or "tenor-macos.py" in src:
        return  # already rewritten
    labels = len(ASM_LABEL.findall(src))
    src = ASM_LABEL.sub(lambda m: m.group(1) + 'TN_MACOS_SYM("' + m.group(2) + '")' + m.group(3), src)
    if labels:
        src = SYM_MACRO + src
    src = rewrite_fns(src, path)
    src = rewrite_callbacks(src)
    src = rewrite_main(src, path)
    # Every top-level assembly left must be written for macOS: after a conditional on __APPLE__ of the
    # unit (tn_lines.c of tenorc, the table above), else it is ELF this script does not know.
    for m in TOP_ASM.finditer(src):
        if not re.search(r"^#\s*(if|elif)\b[^\n]*__APPLE__", src[:m.start()], flags=re.M):
            line = src[m.start():src.find("\n", m.start())]
            die("%s: top-level assembly not written for macOS: %s" % (path, line[:200]))
    tmp = path + ".rewrite"
    with open(tmp, "w", encoding="utf-8", errors="surrogateescape") as f:
        f.write(src)
    os.replace(tmp, path)


# ---------------------------------------------------------------- the C compiler of tenorc

GNU_LD_ONLY = {"-Wl,--push-state,--as-needed", "-Wl,--pop-state", "-s", "-static", "-lpthread"}


def output_of(args):
    for i, a in enumerate(args):
        if a == "-o" and i + 1 < len(args):
            return args[i + 1]
    return None


ELF_MACHINE = {"linux-x86_64": 62, "linux-arm64": 183}  # e_machine: EM_X86_64, EM_AARCH64


def is_foreign(path, target):
    """An object or archive that the target cannot link: ELF for macOS, ELF of another processor for Linux."""
    with open(path, "rb") as f:
        data = f.read()
    machines = set()
    at = data.find(b"\x7fELF")
    while at >= 0:
        if at + 20 <= len(data) and data[at + 4] == 2 and data[at + 5] == 1:  # ELF64, little-endian
            machines.add(int.from_bytes(data[at + 18:at + 20], "little"))
        at = data.find(b"\x7fELF", at + 4)
    if not machines:
        return False
    return target.startswith("macos-") or machines != {ELF_MACHINE[target]}


def defined_symbols(archive):
    out = subprocess.run(["nm", "-g", "--defined-only", archive], capture_output=True, text=True,
                         check=True).stdout
    names = set()
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[1] in ("T", "D", "B", "R", "V", "W"):
            names.add(parts[2])
    return names


def imported_symbols(units):
    names = set()
    for u in units:
        with open(u, encoding="utf-8", errors="surrogateescape") as f:
            names.update(re.findall(r'__asm__\(TN_MACOS_SYM\("([A-Za-z_][A-Za-z0-9_]*)"\)\);', f.read()))
    return names


def compiler(target):
    return TARGETS[target] or [os.environ.get("TENOR_MACOS_HOST_CC", "clang")]


def is_probe(args):
    return ("--version" in args or "-E" in args or any(a.startswith("-print") for a in args)
            or output_of(args) is None)


def runtime_dir(args):
    for a in args:
        if a.startswith("-I") and "/tenor-runtime-" in a:
            return a[2:]
    return None


def cc(args):
    work = os.environ["TENOR_MACOS_WORK"]
    target = os.environ["TENOR_MACOS_TARGET"]
    if is_probe(args):
        # The probes of tenorc (--version, -dM -E, -print-prog-name): the host compiler answers.
        host = os.environ.get("TENOR_MACOS_HOST_CC", "clang")
        os.execvp(host, [host] + args)
    tool = compiler(target)
    macos = target.startswith("macos-")
    arm64 = target.endswith("-arm64")
    with open(os.path.join(work, "commands.jsonl"), "a") as f:
        f.write(json.dumps(args) + "\n")
    # The C of the program, in a compilation or in the link (tenorc --fast compiles program.c there).
    for s in args:
        if s.endswith(".c") and "/tenor-runtime-" not in s:
            rewrite_unit(s)
            with open(os.path.join(work, "units.txt"), "a") as f:
                f.write(s + "\n")
    out = []
    foreign = []
    linking = "-c" not in args
    program = any(s.endswith(".c") and "/tenor-runtime-" not in s for s in args)
    opt = os.environ.get("TENOR_MACOS_OPT", "")
    for a in args:
        if opt and program and re.fullmatch(r"-O[0-3sz]?", a):
            # --opt: the optimization of the C of the program (tenorc --fast gives -O0; the runtime keeps its own).
            out.append("-O" + opt)
            continue
        if a.startswith("-march=") and TARGETS[target]:
            if not arm64:  # zig cc names the CPU as zig does: -mcpu=x86_64_v3
                out.append("-mcpu=" + a[len("-march="):].replace("-", "_"))
            continue
        if linking and TARGETS[target] and a in GNU_LD_ONLY:  # zig cc refuses --push-state
            continue
        if linking and a.endswith((".a", ".o")) and os.path.isfile(a) and is_foreign(a, target):
            foreign.append(a)
            continue
        out.append(a)
    extra = ["-include", os.path.join(work, "macos-compat.h")] if macos else ["-DTN_MACOS_TABLE_TEST"]
    if not macos and os.environ.get("TENOR_MACOS_PAGE_TEST"):
        # The page handling of macOS on Linux, with 16 KiB pages (the test of macos-compat.h).
        extra += ["-D_GNU_SOURCE", "-DTN_MACOS_PAGE_TEST", "-include", os.path.join(work, "macos-compat.h")]
    if not macos and os.environ.get("TENOR_MACOS_PROCESS_TEST"):
        extra += ["-D_GNU_SOURCE", "-DTN_MACOS_PROCESS_TEST", "-include", os.path.join(work, "macos-compat.h")]
    if target == "linux-arm64":
        # musl declares Dl_info itself: the guard of tn_bindings.inc, which declares it for glibc.
        extra.append("-D__USE_GNU")
    if not linking:
        os.execvp(tool[0], tool + extra + out)
    # The link.
    if any(a.endswith(".c") for a in out):
        out = extra + out
    if arm64:
        rt = runtime_dir(args)
        if not rt:
            die("the link has no -I of the runtime of tenorc: " + " ".join(args))
        novt_c = os.path.join(work, "no-virtual-threads.c")
        with open(novt_c, "w") as f:
            f.write(NO_VT_C)
        novt_o = os.path.join(work, "no-virtual-threads.o")
        subprocess.run(tool + ["-std=gnu11", "-O2", "-I" + rt, "-c", novt_c, "-o", novt_o], check=True)
        out.append(novt_o)
    if foreign:
        units_file = os.path.join(work, "units.txt")
        units = sorted(set(open(units_file).read().split())) if os.path.exists(units_file) else []
        stubbed = set()
        for a in foreign:
            stubbed |= defined_symbols(a) & imported_symbols(units)
        fail = json.loads(os.environ.get("TENOR_MACOS_STUB_FAIL", "{}"))
        stub_c = os.path.join(work, "native-stubs.c")
        with open(stub_c, "w") as f:
            f.write("/* tenor-macos.py: functions of native archives built for another system (%s). */\n"
                    % ", ".join(os.path.basename(a) for a in foreign))
            f.write("#include <stdint.h>\n#include <stdio.h>\n#include <stdlib.h>\n")
            for s in sorted(stubbed):
                if s in fail:
                    f.write("uint64_t %s(void) { fputs(%s, stderr); exit(1); }\n" % (s, json.dumps(fail[s] + "\n")))
                else:
                    f.write("uint64_t %s(void) { return 0; }\n" % s)
        stub_o = os.path.join(work, "native-stubs.o")
        subprocess.run(tool + ["-O1", "-c", stub_c, "-o", stub_o], check=True)
        out.append(stub_o)
        with open(os.path.join(work, "stubs.txt"), "w") as f:
            f.write("\n".join(sorted(stubbed)) + "\n")
    if target == "linux-arm64":
        out += ["-static", "-lunwind"]  # runs under qemu-aarch64 without an arm64 sysroot
    os.execvp(tool[0], tool + out)


# ---------------------------------------------------------------- build

def build(argv):
    usage = ("usage: tenor-macos.py build --target %s --output FILE [--opt 0|1|2|3] [--stub-fail SYMBOL=MESSAGE]... "
             "-- TENORC-ARGUMENTS..." % "|".join(TARGETS))
    if "--" not in argv:
        die(usage)
    own, tenorc_args = argv[:argv.index("--")], argv[argv.index("--") + 1:]
    target, output, fail, opt = None, None, {}, ""
    i = 0
    while i < len(own):
        if own[i] == "--target" and i + 1 < len(own) and own[i + 1] in TARGETS:
            target = own[i + 1]
        elif own[i] == "--output" and i + 1 < len(own):
            output = os.path.abspath(own[i + 1])
        elif own[i] == "--opt" and i + 1 < len(own) and own[i + 1] in ("0", "1", "2", "3"):
            opt = own[i + 1]
        elif own[i] == "--stub-fail" and i + 1 < len(own) and "=" in own[i + 1]:
            sym, msg = own[i + 1].split("=", 1)
            fail[sym] = msg
        else:
            die("unknown argument %s\n%s" % (own[i], usage))
        i += 2
    if not target or not output:
        die(usage)
    work = output + ".work"
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(os.path.join(work, "tmp"))
    with open(os.path.join(work, "macos-compat.h"), "w") as f:
        f.write(COMPAT_H)
    env = dict(os.environ, TMPDIR=os.path.join(work, "tmp"), TENOR_MACOS_WORK=work, TENOR_MACOS_TARGET=target,
               TENOR_MACOS_STUB_FAIL=json.dumps(fail), TENOR_MACOS_OPT=opt)
    env.setdefault("ZIG_GLOBAL_CACHE_DIR", os.path.join(work, "zig-cache"))
    env.setdefault("ZIG_LOCAL_CACHE_DIR", env["ZIG_GLOBAL_CACHE_DIR"])
    tenorc = os.environ.get("TENORC", "tenorc")
    cmd = [tenorc, "--backend=c", "--cc=" + os.path.abspath(__file__), "-o", output] + tenorc_args
    print("tenor-macos: %s: %s" % (target, " ".join(cmd)), flush=True)
    if subprocess.run(cmd, env=env).returncode != 0:
        die("tenorc failed")
    if not os.path.isfile(output):
        die("no executable written")
    stubs = os.path.join(work, "stubs.txt")
    if os.path.exists(stubs):
        n = len(open(stubs).read().split())
        print("tenor-macos: %d native functions stubbed (archives built for another system)" % n, flush=True)
    if not os.environ.get("TENOR_MACOS_KEEP"):
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "build":
        build(sys.argv[2:])
    elif os.environ.get("TENOR_MACOS_WORK"):
        cc(sys.argv[1:])
    else:
        die(__doc__)
