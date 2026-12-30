"""A saved game holds the game state as it lies in memory, so one of a build with other allocations (OpenCE 1.1.1b made
room for 64 script nav points a player, not 4) cannot be loaded. The menu does not offer it, the level starts from its
beginning, and the live game and the saved file are left alone: natively, and for the page's save before it leaves."""
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, constant, function, mutated, read, run, structure


def generated(fault=None):
    state = read('source/saved games/game_state.c')
    crc = read('source/memory/crc.c')
    points = constant(read('port/linux/include/halo_port_capacity.h'), 'HALO_PORT_MAXIMUM_NAV_POINTS')
    assert 'game_state_malloc("hud nav points"' in read('source/interface/hud_nav_points.c')
    checksums = '\n'.join([f'#define NAV_POINTS {points}', '#define NAV_POINT_SIZE 12', structure(crc, 'crc_globals'),
                           'static struct crc_globals crc_globals;',
                           *(function(crc, name) for name in ('crc_new', 'build_crc_table', 'crc_checksum_buffer'))])
    code = '\n'.join(function(state, name) for name in (
        'game_state_malloc', 'game_state_gpu_malloc', 'game_state_header_valid', 'game_state_test_persistent_storage',
        'game_state_try_and_load_from_persistent_storage', 'game_state_load_core', 'game_state_web_checkpoint_valid'))
    if fault:
        code = mutated(code, *fault)
    return (('header.inc', structure(read('source/saved games/game_state.h'), 'game_state_header')),
            ('crc.inc', checksums), ('under_test.inc', code))


@pytest.mark.parametrize('case', ['same', 'older', 'newer'])
def test_case(case):
    status, output = run(build('save_layout', generated()), case)
    assert status == 0, output


@pytest.mark.parametrize('fault', [
    # (Continue offered for a save the level then refuses)
    ('header.allocation_size_checksum == (unsigned long)game_state_globals.allocation_size_checksum', 'TRUE'),
    # (a save of another layout loaded over the live game)
    ('header->allocation_size_checksum != game_state_globals.allocation_size_checksum', 'FALSE'),
])
def test_negative_control(fault):
    status, output = run(build('save_layout', generated(fault)), 'older')
    assert status == CHECK_FAILED, output
