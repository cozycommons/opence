/*
FRAME_SCENE.C

What was on the screen and what had just happened in a frame, for the
browser build's frame costs (frame_costs.h): the objects drawn, the
particles and effects alive, a respawn, a vehicle entered or left, a new
part of the level; and what is played. The other builds compile this to
nothing.
*/

#include "cseries.h"
#include "frame_costs.h"

#ifdef HALO_FRAME_COSTS

#include "memory/data.h"
#include "effects/particles.h"
#include "game/game.h"
#include "game/game_engine.h"
#include "game/players.h"
#include "objects/objects.h"
#include "scenario/scenario.h"
#include "bots.h"

extern struct data_array *effect_data;
/* match_report.c */
char const *match_report_map_name(void);

static struct
{
	long units[MAXIMUM_LOCAL_PLAYERS];
	long parents[MAXIMUM_LOCAL_PLAYERS];
	short clusters[MAXIMUM_LOCAL_PLAYERS];
	short bsp;
	long tick;
} scene;

/* (a network game's clock only runs back for its next round; the campaign's
does for a checkpoint too, in the same match. The menu has no map) */
static void frame_scene_tell(
	boolean main_menu_loaded,
	long tick)
{
	struct data_iterator iterator;
	struct player_datum *player;
	int players = 0, bots = 0;

	if (main_menu_loaded)
	{
		frame_scene_match("", FALSE, 0, 0, 0, 0);
		return;
	}
	data_iterator_new(&iterator, player_data);
	while ((player = (struct player_datum *)data_iterator_next(&iterator)) != NULL)
	{
		if (player->quit_out_of_game)
			continue;
		players++;
		if (bots_machine_is_bot(player->network_player_data.machine_index))
			bots++;
	}
	frame_scene_match(match_report_map_name(), game_engine_running() && tick < scene.tick,
		game_engine_running() ? game_engine_get_variant()->game_engine_index : 0,
		players, bots, local_player_count());
}

void frame_scene_update(
	int main_menu_loaded)
{
	unsigned long events = 0;
	long tick = game_time_get();
	short index;

	for (index = 0; index < MAXIMUM_LOCAL_PLAYERS; index++)
	{
		long player_index = local_player_get_player_index(index);
		struct player_datum *player = player_index != NONE ? player_try_and_get(player_index) : NULL;
		long unit_index = player ? player->unit_index : NONE;
		struct object_datum *unit = unit_index != NONE ? object_try_and_get(unit_index) : NULL;
		long parent_index = unit ? unit->object.parent_object_index : NONE;

		if (unit_index != NONE && scene.units[index] != unit_index)
			events |= FLAG(_frame_event_respawn_bit);
		else if (unit && scene.parents[index] != parent_index)
			events |= FLAG(_frame_event_vehicle_bit);
		if (player && player->cluster_index != NONE && scene.clusters[index] != player->cluster_index)
		{
			events |= FLAG(_frame_event_new_area_bit);
			scene.clusters[index] = player->cluster_index;
		}
		scene.units[index] = unit_index;
		scene.parents[index] = parent_index;
	}
	if (scene.bsp != global_structure_bsp_index)
	{
		events |= FLAG(_frame_event_new_bsp_bit);
		scene.bsp = global_structure_bsp_index;
	}
	if (main_menu_loaded)
		events |= FLAG(_frame_event_menu_bit);
	frame_count(_frame_count_particles, particle_data->actual_count)
	frame_count(_frame_count_effects, effect_data->actual_count)
	frame_scene_set(events, tick);
	frame_scene_tell((boolean)main_menu_loaded, tick);
	scene.tick = tick;
}

/* (those a mirror shows, and each player's view of a split screen, count
again: each is drawn again) */
void frame_scene_objects(
	const long *object_indices,
	short count)
{
	short index;
	unsigned long characters = 0, vehicles = 0;

	for (index = 0; index < count; index++)
	{
		struct object_header_datum const *header = object_header_get(object_indices[index]);

		if (header->type == _object_type_biped)
			characters++;
		else if (header->type == _object_type_vehicle)
		{
			long rider_index = header->datum->object.first_child_object_index;

			vehicles++;
			while (rider_index != NONE)
			{
				struct object_header_datum const *rider = object_header_get(rider_index);

				if (rider->type == _object_type_biped)
					characters++;
				rider_index = rider->datum->object.next_object_index;
			}
		}
	}
	frame_count(_frame_count_objects_drawn, count)
	frame_count(_frame_count_characters_drawn, characters)
	frame_count(_frame_count_vehicles_drawn, vehicles)
}

#endif
