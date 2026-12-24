"""The programs prepared for every map: which logged ones go in, and that each row reads back as the renderer reads it."""
from pathlib import Path

import web_common_programs as common

ROOT = Path(__file__).resolve().parents[1]


def test_a_program_two_maps_needed_goes_in_once():
    first = 'x: web program 10 10 0 0 0:a 53:2 57:18421\nweb program 5 5 1 0 53:1 62:1\n'
    second = 'web program 10 28 0 0 0:a 53:2 57:18421\nweb program 10 28 0 0 0:b 53:2\n'
    assert list(common.rows([first, second])) == [[3 << 24, 10 << 16 | 10, 0, 0xa, 53, 2, 57, 0x18421]]
    assert len(list(common.rows([first, second], maps=1))) == 3


def test_what_an_earlier_draw_left_in_unused_stages_is_not_another_program():
    logs = ['web program 14 14 0 0 34:a 35:c140000 46:c00 53:1 62:1\n', 'web program 14 14 0 0 1:1c140000 27:c00 34:a 53:1 62:1\n']
    assert list(common.rows(logs)) == [[3 << 24, 14 << 16 | 14, 34, 0xa, 53, 1, 62, 1]]


def test_the_table_reads_back():
    numbers = [int(number, 16) for number in common.OUTPUT.read_text().replace('\n', ' ').split(',') if number.strip()]
    rows = 0
    while numbers:
        flags, ids = numbers[:2]
        words = numbers[2:2 + (flags >> 24) * 2]
        assert flags >> 24 == len(words) // 2 > 0 and ids >> 16 < 256 and ids & 0xffff < 256
        assert words[::2] == sorted(set(words[::2]))
        numbers = numbers[2 + len(words):]
        rows += 1
    assert rows >= 40
