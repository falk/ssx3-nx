"""Convert Switch game-thread PCs into a Clang sample profile for SSX."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import re
import subprocess
import tempfile


def samples(lines):
    for line in lines:
        if '[PCS]' in line:
            fields = line.partition('[PCS]')[2].split()
            if len(fields) != 48 or not all(re.fullmatch('[0-9a-f]{8}', x) for x in fields):
                raise ValueError('incomplete [PCS] block')
            yield from (int(x, 16) for x in fields)


def location(frames):
    # Attribute inlined helpers to their call site in the generated code.
    if not frames:
        return None
    outer = frames[-1]
    name = outer['FunctionName']
    if not re.fullmatch(r'(?:__imp__)?xbe_sub_[0-9A-F]{8}', name):
        return None
    if not re.fullmatch(r'x86_recomp\.\d+\.cpp', Path(outer['FileName']).name):
        return None
    start = outer['StartLine']
    if not start or outer['Line'] < start:
        return None
    # The SDK's public names are weak aliases. Clang optimizes the bodies.
    # LLVM prefix-encodes the base discriminator below the duplication
    # factor. Distinguish multiple blocks on one generated source line.
    raw = outer.get('Discriminator', 0)
    disc = 0 if raw & 1 else (raw >> 1) & 31
    if (raw & 1) == 0 and raw & 64:
        disc |= (raw >> 2) & 0xfe0
    body = name if name.startswith('__imp__') else '__imp__' + name
    return body, (outer['Line'] - start, disc)


def symbolize(elf, counts):
    result = defaultdict(Counter)
    with tempfile.TemporaryFile(mode='w+') as addresses:
        for pc in counts:
            print(hex(pc), file=addresses)
        addresses.seek(0)
        cmd = ['llvm-symbolizer', '--no-demangle', '--inlines', '--output-style=JSON', '--obj', elf]
        with subprocess.Popen(cmd, stdin=addresses, stdout=subprocess.PIPE) as proc:
            for pc, line in zip(counts, proc.stdout, strict=True):
                item = json.loads(line)
                if int(item['Address'], 16) != pc:
                    raise ValueError('symbolizer address mismatch')
                site = location(item['Symbol'])
                if site:
                    name, offset = site
                    result[name][offset] += counts[pc]
        if proc.returncode:
            raise RuntimeError('llvm-symbolizer failed')
    return result


def write_text(profile, stream):
    for name, body in sorted(profile.items()):
        print(f'{name}:{sum(body.values())}:{body[0, 0]}', file=stream)
        for (offset, disc), n in sorted(body.items()):
            if disc:
                offset = f'{offset}.{disc}'
            print(f' {offset}: {n}', file=stream)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('elf', type=Path)
    parser.add_argument('logs', nargs='+', type=Path)
    parser.add_argument('-o', '--output', type=Path, required=True)
    args = parser.parse_args()
    counts = Counter()
    for path in args.logs:
        try:
            with path.open(errors='replace') as log:
                race = Counter(samples(log))
        except (OSError, ValueError) as error:
            parser.error(f'{path} — {error}')
        if not race:
            parser.error(f'no PC samples in {path}')
        print(f'{path} — {sum(race.values())} samples')
        counts.update(race)
    profile = symbolize(args.elf, counts)
    if not profile:
        parser.error('no generated code resolved, check the matching training ELF and debug info')
    with tempfile.TemporaryDirectory() as tmp:
        text = Path(tmp) / 'sample.txt'
        with text.open('w') as stream:
            write_text(profile, stream)
        subprocess.run(['llvm-profdata', 'merge', '--sample', text, '-o', args.output], check=True)
    total = sum(sum(body.values()) for body in profile.values())
    print(f'{total} guest samples in {len(profile)} functions')


if __name__ == '__main__':
    main()
