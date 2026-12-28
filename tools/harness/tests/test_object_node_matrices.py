"""An object whose node matrices are kept (port/linux/game/object_node_matrices.c) has the ones that would be computed,
however it is moved, animated, scaled, mirrored, attached, detached, or replaced; one that lies still is not computed.
The game's own computing is checked the same way on real objects: tools/stagekit/tests/test_stagekit.py.
"""

import os
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, enum_with, mutated, read, run  # noqa: E402

WAYS = ["move", "turn", "roll", "scale", "mirror", "redefine", "animate", "next-frame", "graph", "interpolate",
        "animate-automatically", "function-value", "device-move", "device-power", "device-reverse",
        "attach", "detach"]
CASES = [*WAYS, "still", "replaced", "loaded", "invalid-root", "soak"]

# (the inputs are compared as longs, reals too: the game is compiled so)
GAME_ALIASING = ("-fno-strict-aliasing",)

# a fault in the code, and the case that must catch it
NEGATIVE_CONTROLS = {
    "position-ignored": (("inputs->position = object->object.position;", "memset(&inputs->position, 0, 12);"), "move"),
    "forward-ignored": (("inputs->forward = object->object.forward;", "memset(&inputs->forward, 0, 12);"), "turn"),
    "up-ignored": (("inputs->up = object->object.up;", "memset(&inputs->up, 0, 12);"), "roll"),
    "scale-ignored": (("inputs->scale = object->object.scale;", "inputs->scale = 0.f;"), "scale"),
    "mirroring-ignored": (("inputs->mirrored = TEST_FLAG(object->object.flags, _object_mirrored_bit) != 0;",
                           "inputs->mirrored = 0;"), "mirror"),
    "definition-ignored": (("inputs->definition_index = object->definition_index;", "inputs->definition_index = 0;"),
                           "redefine"),
    "animation-ignored": (("inputs->animation_index = object->object.animation.state.index;",
                           "inputs->animation_index = 0;"), "animate"),
    "frame-ignored": (("inputs->animation_frame_index = object->object.animation.state.frame_index;",
                       "inputs->animation_frame_index = 0;"), "next-frame"),
    "graph-ignored": (("inputs->animation_graph_index = object->object.animation.animation_graph_index;",
                       "inputs->animation_graph_index = 0;"), "graph"),
    "interpolation-kept": (("object->object.animation.interpolation_frame_count > 0 ||", ""), "interpolate"),
    "automatic-animation-kept": (("TEST_FLAG(object->object.flags, _object_animates_automatically_bit))", "0)"),
                                 "animate-automatically"),
    "overlays-kept": (("object_overlays.count > 0", "object_overlays.count > 1"), "function-value"),
    "device-position-ignored": (("inputs->device_position = device->device.position;", ""), "device-move"),
    "device-power-ignored": (("inputs->device_power = device->device.power;", ""), "device-power"),
    "device-reversal-ignored": (("inputs->device_flags = (long)device->device.flags;", ""), "device-reverse"),
    "attached-kept": (("object->object.parent_object_index != NONE ||", ""), "attach"),
    "not-forgotten": (("DATUM_INDEX_TO_ABSOLUTE_INDEX(object_index)].object_index = NONE;",
                       "DATUM_INDEX_TO_ABSOLUTE_INDEX(object_index)].mirrored += 0;"), "replaced"),
    "not-invalidated": (("object_node_matrices_inputs[index].object_index = NONE;", ";"), "loaded"),
    "bad-root-kept": (("!valid_real_matrix4x3(", "NULL == ("), "invalid-root"),
    "nothing-kept": (("last->object_index != object_index ||", "1 ||"), "still"),
}


def under_test(fault=None):
    types, flags = read("source/objects/object_types.h"), read("source/objects/objects.h")
    enums = enum_with(types, "_object_type_biped") + "\n" + enum_with(flags, "_object_mirrored_bit") + "\n"
    enums += enum_with(read("source/devices/devices.c"), "\t_device_position_reversed_bit") + "\n"
    enums += "enum { MAXIMUM_OBJECTS_PER_MAP = 64, MAXIMUM_NODES_PER_MODEL = 64 };\n"
    enums += "#ifndef MIN\n#define MIN(a, b) ((a) < (b) ? (a) : (b))\n#endif\n"
    enums += "#ifndef MAX\n#define MAX(a, b) ((a) > (b) ? (a) : (b))\n#endif\n#include <stddef.h>\n"
    code = read("port/linux/game/object_node_matrices.c")
    code = code[code.rindex("#include"):].split("\n", 1)[1]
    return (("enums.inc", enums), ("under_test.inc", mutated(code, *fault) if fault else code))


@pytest.mark.parametrize("case", CASES)
def test_case(case):
    status, output = run(build("object_node_matrices", under_test(), flags=GAME_ALIASING), case)
    assert status == 0, output


def test_check_mode(monkeypatch):
    monkeypatch.setenv("HALO_NODE_MATRICES_CHECK", "1")
    status, output = run(build("object_node_matrices", under_test(), flags=GAME_ALIASING), "check-mode")
    assert status == 0, output


@pytest.mark.parametrize("control", NEGATIVE_CONTROLS)
def test_negative_control(control):
    fault, case = NEGATIVE_CONTROLS[control]
    status, output = run(build("object_node_matrices", under_test(fault), flags=GAME_ALIASING), case)
    assert status == CHECK_FAILED, f"the code with a fault ({control}) passed '{case}': the test cannot see it"


if __name__ == "__main__":
    os.environ.pop("HALO_NODE_MATRICES_CHECK", None)
    sys.exit(pytest.main(["-q", __file__]))
