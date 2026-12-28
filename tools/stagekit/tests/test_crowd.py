"""scenarios/crowd.c: 96 bipeds in 16 heaps of 6 among 8 pillars; the player walks about in them."""

BIPEDS, PILLARS = 96, 8
PLAY = dict(seconds=30)


def test_everything_is_in_the_game(play):
    counts = {int(count) for _, count, _ in play("crowd").objects()}
    assert min(counts) >= BIPEDS + PILLARS + 1, counts


def test_the_crowd_moves(play):
    """each second its own state: the replay test (test_stagekit.py) compares something"""
    assert len({state for _, _, state in play("crowd").objects()}) > 5
