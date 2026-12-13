"""Compare pre-link AArch64 symbol sizes. Do not mix in hand-written replacements."""
import argparse
import csv
from collections import Counter
from pathlib import Path
import re
import statistics
import subprocess


def sizes(files):
    result = {}
    files = sorted(files)
    if len(files) != 77:
        raise ValueError(f"Expected 77 guest partitions, found {len(files)}")
    output = subprocess.check_output(["llvm-nm", "-S", "--defined-only", *files], text=True)
    for line in output.splitlines():
        fields = line.split()
        if len(fields) == 4 and fields[2] == "T":
            result[fields[3]] = int(fields[1], 16)
    return result


def entries(files):
    result = {}
    for symbol, size in sizes(files).items():
        if match := re.fullmatch(r"__imp__sub_([\dA-F]{8})", symbol):
            result[int(match[1], 16)] = size
    return result


def profile(path):
    # Self samples only, excluding separately reported executor and timer threads.
    times = Counter()
    active = False
    for line in path.read_text(errors="replace").splitlines():
        if line.startswith("[GPROF] self ("):
            active = True
        elif line.startswith("[GPROF] inclusive"):
            active = False
        elif active and (m := re.match(r"\[GPROF\]\s+[\d.]+% (sub_[0-9A-F]{8}(?:_gen)?)\s+U .*?\(([\d.]+) ms/s\)", line)):
            times[m[1]] += float(m[2])
    return times


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--profile", type=Path)
    parser.add_argument("--clang-only", action="store_true")
    args = parser.parse_args()
    base, out = args.baseline, args.output
    src = base / "src/recomp/gen"
    objects = base / "build/nx-deko/CMakeFiles/ssx3_recomp.dir/src/recomp/gen"
    old = sizes(objects.glob("recomp_[0-9]*.o"))
    dispatch = (src / "recomp_dispatch.c").read_text()
    names = {int(k, 16): v for k, v in re.findall(r"\{ 0x(\w+)u, \(recomp_func_t\)(\w+) \}", dispatch)}
    for addr, name in names.items():
        if name + "_gen" in old:
            names[addr] = name + "_gen"
    baseline = {addr: old[name] for addr, name in names.items() if name in old}
    data = {"ssx_gcc": baseline}
    for compiler in (["clang"] if args.clang_only else ["gcc", "clang"]):
        data["sdk_" + compiler] = entries((out / compiler).glob("x86_recomp.*.o"))
    new = data["sdk_clang"]
    if not args.clang_only:
        assert data["sdk_gcc"].keys() == new.keys()
    expected = {}
    for path in src.glob("recomp_[0-9]*.c"):
        for addr, count in re.findall(r"Original: 0x([0-9A-F]+) - .*?, (\d+) insns\)", path.read_text()):
            expected[int(addr, 16)] = int(count)
    observed = {}
    traps = set()
    unsupported = set()
    for path in (out / "gen").glob("x86_recomp.*.cpp"):
        for body in path.read_text().split("X86_FUNC(__imp__sub_")[1:]:
            addr = int(body[:8], 16)
            observed[addr] = len(re.findall(r"^\s*// [0-9A-F]{8} ", body, re.M))
            if '"unimplemented:' in body:
                unsupported.add(addr)
            if "x86_trap(" in body:
                traps.add(int(body[:8], 16))
    def following(addrs):
        keys = sorted(addrs)
        return dict(zip(keys, keys[1:]))
    old_end, new_end = following(names), following(new)
    common = sorted(baseline.keys() & new.keys())
    text = [k for k in common if 0x11000 <= k < 0x22A6E0 and k not in traps]
    strict = [k for k in text if k in old_end and old_end[k] == new_end.get(k)
              and old_end[k] <= 0x22A6E0 and not names[k].endswith("_gen")]
    print("dispatch entries", len(names), "existing bodies", len(baseline), "SDK bodies", len(new))
    print("trap-containing SDK bodies", len(traps), "shared", len(traps.intersection(common)))
    groups = {"common": common, "text_without_traps": text, "same_next_entry": strict}
    groups["matched_instruction_count"] = [k for k in strict if expected.get(k) == observed.get(k) and observed.get(k)]
    print("unsupported SDK bodies", len(unsupported), "shared", len(unsupported.intersection(common)))
    times = profile(args.profile) if args.profile else {}
    if times:
        hot = sorted((k for k in common if names[k] in times), key=lambda k: -times[names[k]])
        print("profile names", len(times), "matched", len(hot), "with traps", len(traps.intersection(hot)))
        print("profiled unsupported", len(unsupported.intersection(hot)))
        groups["profiled_strict"] = [k for k in hot if k in groups["matched_instruction_count"]]
        groups["top10"] = hot[:10]
        groups["all_profiled"] = hot
        for k in hot[:10]:
            print(names[k], *(d[k] for d in data.values()), "same next", old_end.get(k) == new_end.get(k))
    print("group count", *data.keys(), "(total bytes, median bytes)")
    for title, group in groups.items():
        if not group:
            continue
        print(title, len(group), *[(sum(d[k] for k in group), statistics.median(d[k] for k in group)) for d in data.values()])
    matched = set(groups["matched_instruction_count"])
    strict = set(strict)
    with (out / "sizes.csv").open("w", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(["address", "baseline_name", *data, "same_next_entry", "matched_instruction_count", "sdk_trap", "unsupported", "original_insns", "sdk_insns", "profile_self_ms_per_s_sum"])
        for k in sorted(names.keys() | new.keys()):
            writer.writerow([f"{k:08X}", names.get(k), *(d.get(k) for d in data.values()),
                             int(k in strict), int(k in matched), int(k in traps), int(k in unsupported), expected.get(k), observed.get(k), times.get(names.get(k))])


if __name__ == "__main__":
    main()
