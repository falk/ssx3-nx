#!/usr/bin/env python3
"""Extract the title's embedded NV2A programs for local deko3d builds.

The output belongs beside the generated recompilation sources. It contains
game data. Only exact runtime matches use these shaders.
"""
import argparse
from pathlib import Path
import re
import struct


def vertex_words(program):
    """Match nv2a_vsh_prepare and nv2a_vsh_export, including packed inputs."""
    slots = {}
    out = []
    for reserved, a, b, c in struct.iter_unpack("<4I", program):
        if reserved or a >> 28:
            return None
        control = ((a >> 21 & 127) | (c >> 24 & 15) << 8 | (c >> 16 & 15) << 12 |
                   (c >> 20 & 15) << 16 | (c >> 12 & 15) << 20 | (c >> 2 & 1) << 24 |
                   (c >> 11 & 1) << 25 | (c & 1) << 26)
        out.extend((control, c >> 3 & 255))
        sources = ((a, b >> 26), (b >> 17, b >> 11), (b >> 2, (c >> 28) | ((b & 3) << 4)))
        for swizzle, src in sources:
            mux, reg = src & 3, src >> 2 & 15
            slot = slots.setdefault(a >> 9 & 15, len(slots)) if mux == 2 else 0
            swz = sum((swizzle >> (6 - 2*i) & 3) << (12 + 2*i) for i in range(4))
            out.append(mux | (reg if reg <= 12 else 0) << 2 | slot << 6 |
                       (swizzle >> 8 & 1) << 10 | (c >> 1 & 1) << 11 | swz | (a >> 13 & 255) << 20)
        out.extend((0, 0, 0))
        if c & 1:
            return tuple(out)
    return None


def vertex_programs(data):
    # Xbox vertex shader header (0x2078), then the number of 16-byte instructions.
    for match in re.finditer(rb"\x78\x20[\x01-\x88]\x00", data):
        pos = match.start()
        count = data[pos+2]
        end = pos + 4 + 16 * count
        if pos % 4 or end > len(data):
            continue
        words = vertex_words(data[pos+4:end])
        if not words or len(words) != 8 * count:
            continue
        tag = 2166136261
        for i, word in enumerate(words):
            if i % 8 < 5:
                tag = (tag ^ word) * 16777619 & 0xffffffff
        yield "VS", tag, words


def fragment_programs(data):
    # Xbox D3DPIXELSHADERDEF contains the same four combiner arrays as vkr_spec_words.
    # This title sets the per-stage constant flags and the MSB mux bit.
    for match in re.finditer(rb"[\x01-\x08]\x11\x01\x00", data):
        pos = match.start() - 53 * 4
        if pos < 0 or pos % 4 or pos + 240 > len(data):
            continue
        d = struct.unpack_from("<60I", data, pos)
        if d[54] > 0xfffff or 0xffffffff not in d[57:59]:
            continue
        count = d[53] & 255
        base = [1]
        for offset in (34, 0, 45, 26):
            base.extend(d[offset:offset+count])
            base.extend([0] * (8-count))
        # Untextured passes can disable a single texture stage. The usual
        # alpha tests are disabled and GL_GREATER, with a dynamic reference.
        for stages in ((1, 0) if d[54] == 1 else (d[54],)):
            for alpha in (0, 0x204):
                words = tuple(base + [d[8], d[9], d[53], stages, 1, alpha])
                tag = 0
                for word in words:
                    tag = (tag * 16777619 ^ word) & 0xffffffff
                yield "FS", tag, words


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("xbe", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    data = args.xbe.read_bytes()
    if data[:4] != b"XBEH":
        parser.error("Expected an Xbox executable")
    vs = set(vertex_programs(data))
    fs = set(fragment_programs(data))
    records = [f"[{stage}] {tag:08x} " + " ".join(f"{word:08x}" for word in words)
               for stage, tag, words in sorted(vs | fs)]
    result = "\n".join(records) + "\n"
    if not args.output.exists() or args.output.read_text() != result:
        args.output.write_text(result)
    print(f"deko3d: {len(vs)} vertex and {len(fs)} fragment shaders from {args.xbe.name}")


if __name__ == "__main__":
    main()
