/*
CROWD.C

Bipeds in heaps about the player, in each other's way, among pillars
(tests/test_crowd.py): they fall, land on one another, are pushed apart and
come to rest, the player walking through them. The physics' work each tick,
and its results the same every time and from build to build.
*/

#include "../stagekit.h"

/* StageKit's own numbers: heaps, bipeds in one, and pillars */
enum
{
	CROWD_HEAPS_ACROSS = 4,
	CROWD_HEAP_BIPEDS = 6,
	CROWD_PILLARS = 8,
};

static void crowd_build(
	struct stage *stage)
{
	real_rectangle3d pillar = { { -0.3f, 0.3f, -0.3f, 0.3f, 0.f, 1.5f } };
	real_point3d position;
	long heap, index;

	for (heap = 0; heap < CROWD_HEAPS_ACROSS * CROWD_HEAPS_ACROSS; heap++)
	{
		for (index = 0; index < CROWD_HEAP_BIPEDS; index++)
		{
			/* (each a little to a side of the one under it, so that they slide off) */
			position.x = 1.5f + 1.7f * (heap % CROWD_HEAPS_ACROSS) + 0.13f * (index % 3);
			position.y = -2.6f + 1.7f * (heap / CROWD_HEAPS_ACROSS) + 0.11f * (index % 2);
			position.z = 0.1f + 1.1f * index;
			prop_biped(stage, &position);
		}
	}
	for (index = 0; index < CROWD_PILLARS; index++)
	{
		position.x = 2.4f + 1.7f * (index % 4);
		position.y = -1.6f + 3.4f * (index / 4);
		position.z = 0.f;
		prop_obstacle(stage, "stagekit\\pillar", &pillar, &position);
	}
}

struct stagekit_scenario const scenario_crowd = {
	"crowd", "bipeds falling in heaps among pillars, the player walking through them", crowd_build };
