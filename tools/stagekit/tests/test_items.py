"""scenarios/items.c: 36 pieces of equipment dropped on the floor, a box and a platform, which rises at 10 seconds and
comes down at 14. What the items do each second is
in the hash of every object's state, which test_stagekit.py compares."""

ITEMS, BOXES = 36, 2
CUES = [(10, "device_set_position elevator 1"), (14, "device_set_position elevator 0")]
PLAY = dict(seconds=20, cues=CUES)


def test_everything_is_in_the_game(play):
    counts = {int(count) for _, count, _ in play("items").objects()}
    assert min(counts) >= ITEMS + BOXES + 1, counts
