"""The programs prepared for every map: which logged ones go in, and that each row reads back as the renderer reads it."""
from pathlib import Path

import web_common_programs as common

ROOT = Path(__file__).resolve().parents[1]


def test_a_program_two_maps_needed_goes_in_once():
    first = 'x: web program 10 10 0 0 0:a 57:18421\nweb program 5 5 1 0 1:ff\n'
    second = 'web program 10 28 0 0 0:a 57:18421\nweb program 10 28 0 0 0:b\n'
    assert list(common.rows([first, second])) == [[2 << 24, 10 << 16 | 10, 0, 0xa, 57, 0x18421]]
    assert len(list(common.rows([first, second], maps=1))) == 3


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
