#!/usr/bin/env python3
"""Make port/linux/src/web_common_programs.inc from logs of played matches.

Play a few maps in the web build, each in a browser profile of its own, with ?set=HALO_GPU_LOG_PROGRAMS=1, and save each
page's console to a file. A program first needed on at least two of them goes in: one map's own materials stay out.

    python3 tools/web_common_programs.py bloodgulch.log carousel.log wizard.log
"""
from collections import Counter
from pathlib import Path
import re
import sys

LINE = re.compile(r'web program (\d+) (\d+) ([01]) ([01])((?: \d+:[0-9a-f]+)+)')
# The combiner state's words (D3DRS_PS*, port/include/xdk/xdk_pdb.h): alpha inputs, alpha outputs, colour inputs, colour outputs.
STAGES, COMBINER_COUNT = (0, 26, 34, 45), 53
OUTPUT = Path(__file__).resolve().parents[1] / 'port/linux/src/web_common_programs.inc'


def used(words):
    """The state its shader is made from: a stage past the combiner count holds what an earlier draw left there."""
    state = [(int(index), int(value, 16)) for index, value in (word.split(':') for word in words.split())]
    count = dict(state).get(COMBINER_COUNT, 0) & 0xff
    return tuple(pair for pair in state if not any(first + count <= pair[0] < first + 8 for first in STAGES))


def rows(logs, maps=2):
    seen, declarations = Counter(), {}
    for log in logs:
        found = {(program, immediate, plasma, used(words)): declaration for program, declaration, immediate, plasma, words in LINE.findall(log)}
        seen.update(found.keys())
        declarations.update({draw: declaration for draw, declaration in found.items() if draw not in declarations})
    for draw, count in sorted(seen.items(), key=lambda item: (int(item[0][0]), item[0])):
        (program, immediate, plasma, words), declaration = draw, declarations[draw]
        if count < maps:
            continue
        flags = int(immediate) << 16 | int(plasma) << 17 | len(words) << 24
        yield [flags, int(program) << 16 | int(declaration)] + [number for index, value in words for number in (index, value)]


if __name__ == '__main__':
    table = list(rows([Path(name).read_text(errors='replace') for name in sys.argv[1:]]))
    OUTPUT.write_text(''.join('\t' + ', '.join(f'0x{number:x}' for number in row) + ',\n' for row in table))
    print(f'{len(table)} programs, {sum(map(len, table)) * 4} bytes')
