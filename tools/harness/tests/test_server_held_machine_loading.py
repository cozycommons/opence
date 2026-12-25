"""A machine left out of the start for a map download (network_server_manager.c): once its need ends it is neither
waited for nor timed out while the others load, and joins in progress once the game has begun; a machine told to load
is still waited for, and dropped when the wait runs out. One gone silent in the lobby is left out in the same way."""
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, constant, enum_with, function, mutated, read, run  # noqa: E402

CASES = ['need-ended-not-loading', 'need-ended-check-complete', 'need-ended-not-timed-out', 'need-ended-joins-late',
         'told-machine-waited-for', 'told-machine-timed-out', 'still-downloading', 'no-player-asks-on',
         'silent-not-waited-for', 'heard-waited-for', 'new-lobby-waited-for', 'silent-alone-waited-for',
         'silent-joins-once-heard', 'silent-timed-out']
FUNCTIONS = ('network_game_server_client_machine_is_joined_to_game', 'network_game_server_machine_is_silent',
             'network_game_server_have_all_machines_have_precached', 'network_game_server_client_machine_timed_out',
             'network_game_server_client_machine_heard', 'network_game_server_all_machines_have_loaded',
             'network_game_server_discard_held_players',
             'network_game_server_queue_held_players', 'network_game_server_release_map_fetchers',
             'network_game_server_client_machine_game_loading_complete',
             'network_game_server_check_loading_complete', 'network_game_server_balance_teams_step',
             'network_game_server_idle_pregame_tasks')

# a fault in network_server_manager.c, the function it is in, and the case that must catch it
NEGATIVE_CONTROLS = {
    'pending-loading': (('\t\t\t!network_game_server_map_pending[client_machine_index] &&\n', ''),
                        'network_game_server_client_machine_game_loading_complete', 'need-ended-not-loading'),
    'pending-holds-check': (('\t\t\t!network_game_server_map_pending[client_machine_index] &&\n', ''),
                            'network_game_server_check_loading_complete', 'need-ended-check-complete'),
    'pending-timed-out': ((' &&\n\t\t\t\t\t!network_game_server_map_pending[i])', ')'),
                          'network_game_server_idle_pregame_tasks', 'need-ended-not-timed-out'),
    'nothing-waited-for': (('\t\t\t!TEST_FLAG(client_machine->flags, _network_client_machine_level_loaded_bit))',
                            '\t\t\t0)'),
                           'network_game_server_client_machine_game_loading_complete', 'told-machine-waited-for'),
    'nothing-timed-out': (('\t\t\t\t\t!network_game_server_map_pending[i])', '\t\t\t\t\t0)'),
                          'network_game_server_idle_pregame_tasks', 'told-machine-timed-out'),
    'released-in-pregame': (('\t\tif (server->state != _network_game_server_state_ingame)\n\t\t\tcontinue;\n', ''),
                            'network_game_server_release_map_fetchers', 'need-ended-joins-late'),
    'silent-waited-for': (('network_game_server_machine_is_silent(server, i)', '0'),
                          'network_game_server_have_all_machines_have_precached', 'silent-not-waited-for'),
    'heard-left-out': (('since > NETWORK_GAME_SERVER_LOBBY_SILENCE', 'since > 0'),
                       'network_game_server_machine_is_silent', 'heard-waited-for'),
    'mcc-left-out': ((' ||\n\t\tmcc_level_name(server->game.map.name))', ')'),
                     'network_game_server_machine_is_silent', 'heard-waited-for'),
    'new-lobby-left-out': (('\t\tsince = network_game_server_lobby_time;\n', '\t\t;\n'),
                           'network_game_server_machine_is_silent', 'new-lobby-waited-for'),
    'started-for-nobody': (('silent && !ready', 'silent && !ready && 0'), 'network_game_server_have_all_machines_have_precached', 'silent-alone-waited-for'),
    'silent-joins': (('network_game_server_silent_at_start[machine_index] &&', '0 &&'),
                     'network_game_server_release_map_fetchers', 'silent-joins-once-heard'),
    'start-hears-silent': ((' &&\n\t\t\t!network_game_server_silent_at_start[client_machine_index])', ')'),
                           'network_game_server_all_machines_have_loaded', 'silent-joins-once-heard'),
    'silent-keeps-slot': (('network_game_server_silent_at_start[machine->machine_index]', '0'),
                          'network_game_server_client_machine_timed_out', 'silent-timed-out'),
    'started-with-nobody': (('network_game_server_client_machine_join_times[machine_index] = system_milliseconds();',
                             'network_game_server_start_late_joiner(server, machine);'),
                            'network_game_server_release_map_fetchers', 'no-player-asks-on'),
}


def generated(fault=None, faulty_function=None):
    server = read('source/networking/network_server_manager.c')
    limits = read('port/linux/include/halo_port_limits.h')
    config = ''
    for name in ('HALO_PORT_MAXIMUM_NETWORK_MACHINES', 'HALO_PORT_MAXIMUM_NETWORK_PLAYERS',
                 'HALO_PORT_MAXIMUM_NETWORK_MESSAGE_SIZE'):
        config += f'#define {name} {constant(limits, name)}\n'
    config += f'#define MILLISECONDS_PER_SECOND {constant(read("source/cseries/cseries.h"), "MILLISECONDS_PER_SECOND")}\n'
    config += f'#define MAXIMUM_LOCAL_PLAYERS {constant(read("source/game/players.h"), "MAXIMUM_LOCAL_PLAYERS")}\n'
    for member in ('_network_client_machine_validated_bit', '_network_game_server_state_pregame',
                   'NETWORK_GAME_SERVER_PLAYERLESS_MACHINE_TIMEOUT'):
        config += enum_with(server, member) + '\n'
    code = ''
    for name in FUNCTIONS:
        text = function(server, name)
        if fault and name == faulty_function:
            text = mutated(text, *fault)
        text = text.replace('network_game_server_all_machines_have_loaded(\n', 'real_all_machines_have_loaded(\n')
        if not text.startswith('static '):
            text = 'static ' + text
        code += text + '\n'
    return (('config.inc', config), ('under_test.inc', code))


@pytest.mark.parametrize('case', CASES)
def test_held_machine_loading(case):
    status, output = run(build('server_held_machine_loading', generated()), case)
    assert status == 0, output


@pytest.mark.parametrize('control', NEGATIVE_CONTROLS)
def test_negative_control(control):
    fault, faulty_function, case = NEGATIVE_CONTROLS[control]
    status, output = run(build('server_held_machine_loading', generated(fault, faulty_function)), case)
    assert status == CHECK_FAILED, f'network_server_manager.c with a fault ({control}) passed {case!r}: the test cannot see it'
