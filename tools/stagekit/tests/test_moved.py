"""scenarios/moved.c: seven pieces of scenery, each lying still for some seconds before a cue moves it. What they do
is in the hash of every object's state, node matrices and all, which test_stagekit.py compares between a game that
keeps an unmoved object's matrices and one that computes every object's each tick."""

SCENERY = 7
CUES = [(3, "object_teleport teleported away"),
        (4, "scenery_animation_start animated \"stagekit\\rising\" rise"),
        (5, "object_set_scale scaled 2 0"),
        (6, 'objects_attach carrier "" rider ""'),
        # (its rider with it)
        (8, "object_teleport carrier away"),
        (10, "objects_detach carrier rider"),
        (11, "object_teleport carrier back"),
        (12, "object_teleport rider back"),
        (13, "object_destroy remade"),
        (14, "object_create remade"),
        (15, "object_set_scale scaled 0.5 0"),
        (16, "object_teleport teleported back"),
        (17, "scenery_animation_start animated \"stagekit\\rising\" rise")]
PLAY = dict(seconds=20, cues=CUES)


def test_every_cue_does_something(play):
    """the hash is another one the second after each cue (scenery alone changes nothing between them: the player
    stands still)"""
    hashes = {round((int(tick) - play("moved").start) / 30): value for tick, _, value in play("moved").objects()}
    same = [cue for cue in CUES if hashes[cue[0] + 1] == hashes[cue[0] - 1]]
    assert not same


def test_everything_is_in_the_game(play):
    counts = {second: int(count) for second, (_, count, _) in enumerate(play("moved").objects())}
    assert max(counts.values()) >= SCENERY + 1, counts
    # (one deleted for a second)
    assert len(set(counts.values())) == 2, counts
