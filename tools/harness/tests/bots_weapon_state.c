/*
BOTS_WEAPON_STATE.C (test)

What a bot knows of its weapon (port/linux/game/bots.c): whether it is spent,
how full it is and whether a reload would help. The plasma rifle and plasma
pistol have a magazine block that holds no rounds (they run on a battery): by
the rounds alone a full one is spent, and a bot puts it away. Weapons here are
a plasma rifle, a pistol (12 loaded, 120 carried at most) and a weapon with no
magazines. test_bots_weapon_state.py takes the code (under_test.inc).
*/

#include "harness.h"

#define PIN(value, low, high) ((value) < (low) ? (low) : (value) > (high) ? (high) : (value))

struct tag_block { long count; void *address; };
struct weapon_magazine_definition { short rounds_total_maximum; short rounds_loaded_maximum; };
struct weapon_definition { struct { struct tag_block magazines; } weapon; };
struct weapon_magazine { short rounds_total; short rounds_loaded; };
struct weapon_datum
{
	long definition_index;
	struct { real age; struct weapon_magazine magazines[2]; } weapon;
};

enum { PLASMA_RIFLE, PISTOL, NO_MAGAZINES, NUMBER_OF_DEFINITIONS };

static struct weapon_magazine_definition battery_magazine = { 0, 0 };
static struct weapon_magazine_definition pistol_magazine = { 120, 12 };
static struct weapon_definition definitions[NUMBER_OF_DEFINITIONS] =
{
	{ { { 1, &battery_magazine } } },
	{ { { 1, &pistol_magazine } } },
	{ { { 0, NULL } } },
};
static struct weapon_datum held;

#define weapon_get(index) ((void)(index), &held)
#define weapon_definition_get(index) (&definitions[index])
#define TAG_BLOCK_GET_ELEMENT(block, index, type) (&((type *)(block)->address)[index])

#include "under_test.inc"

static void hold(long definition_index, real age, short loaded, short total)
{
	memset(&held, 0, sizeof(held));
	held.definition_index = definition_index;
	held.weapon.age = age;
	held.weapon.magazines[0].rounds_loaded = loaded;
	held.weapon.magazines[0].rounds_total = total;
}

int main(int argc, char **argv)
{
	const char *case_name = argc > 1 ? argv[1] : "";

	CASE("battery")
	{
		hold(PLASMA_RIFLE, 0.0f, 0, 0);
		CHECK(!bots_weapon_empty(0), "a full plasma rifle is taken for spent");
		CHECK(bots_weapon_loaded(0) == 1.0f, "a full plasma rifle is not full");
		hold(PLASMA_RIFLE, 0.75f, 0, 0);
		CHECK(!bots_weapon_empty(0), "a plasma rifle with battery left is taken for spent");
		CHECK(bots_weapon_loaded(0) == 0.25f, "a plasma rifle's battery is not read");
		CHECK(!bots_weapon_can_reload(0, 0.75f), "a plasma rifle is reloaded");
		hold(PLASMA_RIFLE, 1.0f, 0, 0);
		CHECK(bots_weapon_empty(0), "a plasma rifle with a dead battery is not spent");
		CHECK(bots_weapon_loaded(0) == 0.0f, "a dead battery is not empty");
		return 0;
	}
	CASE("rounds")
	{
		hold(PISTOL, 0.0f, 12, 0);
		CHECK(!bots_weapon_empty(0) && bots_weapon_loaded(0) == 1.0f, "a loaded pistol is not full");
		CHECK(!bots_weapon_can_reload(0, 0.75f), "a pistol with none carried is reloaded");
		hold(PISTOL, 0.0f, 6, 24);
		CHECK(bots_weapon_loaded(0) == 0.5f, "half a magazine is not half");
		CHECK(bots_weapon_can_reload(0, 0.75f), "half a magazine is not reloaded");
		CHECK(!bots_weapon_can_reload(0, 0.5f), "a magazine at the threshold is reloaded");
		hold(PISTOL, 0.0f, 0, 24);
		CHECK(!bots_weapon_empty(0), "a pistol with rounds carried is taken for spent");
		hold(PISTOL, 0.0f, 0, 0);
		CHECK(bots_weapon_empty(0), "a dry pistol is not spent");
		CHECK(!bots_weapon_can_reload(0, 0.75f), "a dry pistol is reloaded");
		return 0;
	}
	CASE("no-magazines")
	{
		hold(NO_MAGAZINES, 0.0f, 0, 0);
		CHECK(!bots_weapon_empty(0) && bots_weapon_loaded(0) == 1.0f, "a weapon without magazines is taken for spent");
		CHECK(!bots_weapon_can_reload(0, 0.75f), "a weapon without magazines is reloaded");
		hold(NO_MAGAZINES, 1.0f, 0, 0);
		CHECK(bots_weapon_empty(0), "a weapon without magazines and a dead battery is not spent");
		return 0;
	}
	fprintf(stderr, "no case %s\n", case_name);
	return 2;
}
