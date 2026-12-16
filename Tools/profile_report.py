#!/usr/bin/env python3
"""Barnyard-NX: turns the sampling profiler's profile-NNN.txt files into a report.

    python tools/profile_report.py build-switch-dk/Barnyard-NX.elf profile-001.txt [profile-002.txt ...] [--top 40]

Self time by function (the outermost function a sample's address is in, inlined code counted in the function it was
inlined into), the innermost inlined function at the top addresses, and the callers of the hottest functions.
"""
import collections
import subprocess
import sys

ADDR2LINE = "C:/devkitPro/devkitA64/bin/aarch64-none-elf-addr2line.exe"


def symbolise(elf, addrs):
    """addr -> (outermost function, innermost function)"""
    # -a prints each address before its (function, file:line) pairs; with -i there is one pair per inlining level,
    # innermost first. Addresses go in on stdin, so there is no command-line length limit
    addrs = sorted(addrs)
    out = subprocess.run([ADDR2LINE, "-a", "-f", "-C", "-i", "-e", elf], input="\n".join("%x" % a for a in addrs),
                         capture_output=True, text=True, check=True).stdout.splitlines()
    result, cur, block = {}, None, []
    for line in out + ["0x"]:
        if line.startswith("0x"):
            if cur is not None:
                names = block[0::2] or ["??"]  # function, location, function, location ...
                result[cur] = (names[-1], names[0])
            cur, block = (int(line, 16) if len(line) > 2 else None), []
        else:
            block.append(line)
    return result


def short(name, width=90):
    name = name.replace("Toshi::", "")
    return name if len(name) <= width else name[: width - 3] + "..."


def main():
    args = sys.argv[1:]
    top = 40
    if "--top" in args:
        i = args.index("--top")
        top = int(args[i + 1])
        del args[i: i + 2]
    elf, files = args[0], args[1:]

    samples = collections.Counter()  # (pc, lr) -> count
    for f in files:
        for line in open(f):
            if line.startswith("#"):
                continue
            pc, lr, n = line.split()
            samples[(int(pc, 16), int(lr, 16))] += int(n)

    total = sum(samples.values())
    syms = symbolise(elf, {a for k in samples for a in k if a > 1})
    syms[1] = ("<outside the executable>", "<outside the executable>")

    by_func = collections.Counter()
    by_inner = collections.Counter()
    callers = collections.defaultdict(collections.Counter)
    for (pc, lr), n in samples.items():
        outer, inner = syms.get(pc, ("??", "??"))
        by_func[outer] += n
        by_inner[inner] += n
        callers[outer][syms.get(lr, ("??", "??"))[0]] += n

    print("%d samples\n\nSelf time by function:" % total)
    for name, n in by_func.most_common(top):
        print("%6.2f%%  %s" % (100.0 * n / total, short(name)))

    print("\nSelf time by innermost inlined function:")
    for name, n in by_inner.most_common(top // 2):
        print("%6.2f%%  %s" % (100.0 * n / total, short(name)))

    print("\nCallers (link register) of the ten hottest:")
    for name, _ in by_func.most_common(10):
        print("  %s" % short(name))
        for c, n in callers[name].most_common(4):
            print("      %5.2f%%  %s" % (100.0 * n / total, short(c, 80)))


if __name__ == "__main__":
    main()
