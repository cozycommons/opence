/*
MATCH_REPORT.C

The browser build tells its page when a multiplayer game starts and how it
ended (web_library.js's web_js_post_later, kind 7, as JSON): the map, the gametype,
the teams' scores and each player's score, kills, deaths, result and stats, as this
machine's own scoreboard has them; each kill, for the page's kill feed; and a
host's map it does not have. The other builds compile this to nothing.

Called from the main loop every frame (main.c).
*/

#include "cseries.h"

#ifdef HALO_WEB

#include "cseries_windows.h"

#include "cache/cache_files.h"
#include "memory/data.h"
#include "networking/network_game_globals.h"
#include "networking/network_game_manager.h"
#include "networking/network_client_manager.h"
#include "networking/network_server_manager_internal.h"
#include "game/game.h"
#include "game/game_engine.h"
#include "game/players.h"
#include "main/main.h"
#include "objects/damage.h"
#include "tag_files/tag_files.h"
#include "match_stats.h"

#include "../src/server_json.h" /* port: port/linux/src/server_json.c */
#include "../../web/src/web_shared.h" /* port: port/web/src/web_main.c */
#include "bots.h"
#include "network_distributed.h"
#include "custom_edition_cache.h"
#include "mcc_cache.h"

#include <stdlib.h>
#include <string.h>

/* web_library.js: queued for the page without waiting on its thread, which frees the text */
void web_js_post_later(int kind, char *text);

enum
{
	WEB_POST_MATCH = 7,
	/* the last kill reaches a client a little after the end does */
	SCORES_SETTLE_TICKS = TICKS_PER_SECOND,
	MAXIMUM_REPORTED_PLAYERS = 32,
	MAP_WAIT_MILLISECONDS = 1500,
	/* game_engine_oddball.c's _oddball_terminator, the ball scored by kills */
	ODDBALL_TERMINATOR = 2,
};

static void match_report_send(const char *text)
{
	char *copy = text ? strdup(text) : NULL;

	if (copy)
		web_js_post_later(WEB_POST_MATCH, copy);
}

static struct
{
	boolean playing;
	boolean campaign;
	boolean over;
	boolean told;
	boolean cut_short;
	long last_time;
	long over_time;
	real seconds;
} match_report;

static char match_report_leave_reason[32];

void match_report_set_leave_reason(
	char const *reason)
{
	if (!reason || !reason[0])
	{
		match_report_leave_reason[0] = 0;
		return;
	}
	/* Keep the first specific disconnect reason until left is emitted. */
	if (!match_report_leave_reason[0])
		snprintf(match_report_leave_reason, sizeof(match_report_leave_reason), "%s", reason);
}

static void match_report_send_left(
	void)
{
	struct server_json json;
	char const *reason = match_report_leave_reason[0] ? match_report_leave_reason : "quit";

	server_json_begin(&json);
	server_json_object_begin(&json, NULL);
	server_json_string(&json, "event", "left");
	server_json_string(&json, "reason", reason);
	server_json_object_end(&json);
	if (!json.failed)
		match_report_send(server_json_text(&json));
	server_json_free(&json);
	match_report_leave_reason[0] = 0;
}

static struct
{
	char name[64];
	unsigned long since;
} map_wait;

char const *match_report_map_name(
	void)
{
	struct network_game_server *server = global_network_game_server_get();
	struct network_game_client *client = global_network_game_client_get();
	struct network_game *game = server ? network_game_server_get_game(server) :
		client ? network_game_client_get_game(client) : NULL;
	char const *path = game && game->map.name[0] ? game->map.name : main_get_map_name();
	char const *name = path ? strrchr(path, '\\') : NULL;

	return name ? name + 1 : path ? path : "";
}

/* King and Oddball count time, in ticks: told in seconds */
static boolean match_report_score_is_time(
	void)
{
	struct game_variant const *variant = game_engine_get_variant();

	switch (variant->game_engine_index)
	{
	case game_engine_king:
		return TRUE;
	case game_engine_oddball:
		return variant->game_engine_variant.oddball.oddball_ball_type != ODDBALL_TERMINATOR;
	default:
		return FALSE;
	}
}

static long match_report_score(
	long score)
{
	return match_report_score_is_time() ? score / TICKS_PER_SECOND : score;
}

typedef char match_slot_limit_assert[HALO_PORT_MAXIMUM_NETWORK_PLAYERS <= MATCH_SLOTS ? 1 : -1];

void match_report_start(void)
{
	struct data_iterator iterator;
	boolean late = network_game_distributed_client() && network_game_client_late_join_time > 0;

	if (!game_engine_running())
		return;
	csmemset(&match_report, 0, sizeof(match_report));
	match_report_leave_reason[0] = 0;
	match_stats_start(TICKS_PER_SECOND, late);
	data_iterator_new(&iterator, player_data);
	/* (even this machine's players were added on the host before it loaded) */
	while (data_iterator_next(&iterator))
		match_stats_join(iterator.datum_index, !late);
}

void match_report_statistics(long player_index, const struct game_statistics *statistics)
{
	match_stats_streak(player_index, statistics->kills[0], statistics->deaths,
		statistics->kills_in_a_row, statistics->multiple_kills);
}

static void match_report_name(char *name, const struct player_datum *player)
{
	short index;

	for (index = 0; index < (short)NUMBEROF(player->name) && player->name[index]; index++)
		name[index] = player->name[index] >= 32 && player->name[index] < 127 ? (char)player->name[index] : '?';
	name[index] = 0;
}

static void match_report_feed_player(struct server_json *json, const char *key, long player_index)
{
	const struct player_datum *player = player_get(player_index);
	char name[NUMBEROF(player->name) + 1];

	match_report_name(name, player);
	server_json_object_begin(json, key);
	server_json_string(json, "name", name);
	server_json_integer(json, "team", game_engine_get_variant()->universal_variant.teams ? (long long)player->team_index : -1);
	server_json_boolean(json, "local", player->local_player_index != NONE);
	server_json_object_end(json);
}

static void match_report_feed(long killer, long victim, boolean friendly, const char *damage)
{
	struct server_json json;

	server_json_begin(&json);
	server_json_object_begin(&json, NULL);
	server_json_string(&json, "event", "kill");
	server_json_string(&json, "cause", match_stats_cause(damage));
	server_json_boolean(&json, "friendly", friendly && killer != NONE && killer != victim);
	match_report_feed_player(&json, "victim", victim);
	if (killer != NONE && killer != victim)
		match_report_feed_player(&json, "killer", killer);
	else
		server_json_boolean(&json, "suicide", killer == victim);
	server_json_object_end(&json);
	if (!json.failed)
		match_report_send(server_json_text(&json));
	server_json_free(&json);
}

void match_report_kill(long killer, long victim, boolean friendly)
{
	extern const struct damage_data *match_report_damage;
	const char *damage = match_report_damage ? tag_get_name(match_report_damage->definition_index) : NULL;

	if (match_report_damage && TEST_FLAG(match_report_damage->flags, _damage_no_statistics_bit))
		return;
	match_stats_kill(killer, victim, friendly, damage, game_time_get());
	if (!player_get(victim)->quit_out_of_game)
		match_report_feed(killer, victim, friendly, damage);
	if (!network_game_distributed_client())
	{
		match_report_statistics(victim, &player_get(victim)->statistics);
		if (killer != NONE && killer != victim)
			match_report_statistics(killer, &player_get(killer)->statistics);
	}
}

static long individual_score(long index)
{
	return game_engine && game_engine->get_player_score ?
		game_engine->get_player_score(index, _get_score_individual) : 0;
}

static void match_report_observe(long now)
{
	struct match_score scores[MATCH_SLOTS];
	boolean teams = game_engine_get_variant()->universal_variant.teams != 0;
	struct data_iterator iterator;
	struct player_datum *player;
	int count = 0;

	data_iterator_new(&iterator, player_data);
	while ((player = (struct player_datum *)data_iterator_next(&iterator)) != NULL)
	{
		if (player->quit_out_of_game)
			continue;
		match_stats_life(iterator.datum_index, player->unit_index, now);
		if (!teams)
		{
			scores[count].player = iterator.datum_index;
			scores[count++].score = individual_score(iterator.datum_index);
		}
	}
	if (teams)
	{
		for (count = 0; count < 2; count++)
		{
			scores[count].player = count;
			scores[count].score = game_engine_get_team_score(count);
		}
	}
	match_stats_scores(scores, count, now);
}

static void match_report_mode(struct server_json *json, short engine, const union multiplayer_statistics *mode)
{
	switch (engine)
	{
	case game_engine_ctf:
		match_stats_ctf(json, mode->ctf_statistics.flag_grabs, mode->ctf_statistics.flag_returns,
			mode->ctf_statistics.flag_scores);
		break;
	case game_engine_oddball:
		match_stats_oddball(json, mode->oddball_statistics.time_with_the_ball,
			mode->oddball_statistics.ball_carrier_kills, mode->oddball_statistics.kills_as_ball_carrier);
		break;
	case game_engine_king:
		match_stats_king(json, mode->king_statistics.time_on_hill);
		break;
	case game_engine_race:
		match_stats_race(json, mode->race_statistics.laps, mode->race_statistics.best_lap_time);
		break;
	}
}

static void match_report_post(
	char const *event,
	boolean scores)
{
	static char const *const engines[] = { "none", "ctf", "slayer", "oddball", "king", "race" };
	struct game_variant const *variant = game_engine_get_variant();
	boolean teams = variant->universal_variant.teams != 0;
	short engine = variant->game_engine_index;
	struct server_json json;
	struct data_iterator iterator;
	struct player_datum *player;
	long players[MAXIMUM_REPORTED_PLAYERS];
	short count = 0;
	short row, winning_row = NONE;
	long winner = NONE;

	server_json_begin(&json);
	server_json_object_begin(&json, NULL);
	server_json_string(&json, "event", event);
	server_json_string(&json, "map", match_report_map_name());
	server_json_string(&json, "gametype", VALID_INDEX(engine, NUMBEROF(engines)) ? engines[engine] : "none");
	server_json_boolean(&json, "teams", teams);
	server_json_integer(&json, "score_to_win", variant->universal_variant.score_to_win);
	if (scores)
	{
		server_json_integer(&json, "seconds", (long long)match_report.seconds);
		server_json_boolean(&json, "cut_short", match_report.cut_short);
		server_json_boolean(&json, "timed_score", match_report_score_is_time());
		if (teams)
		{
			server_json_array_begin(&json, "team_scores");
			server_json_integer(&json, NULL, match_report_score(game_engine_get_team_score(0)));
			server_json_integer(&json, NULL, match_report_score(game_engine_get_team_score(1)));
			server_json_array_end(&json);
		}
		data_iterator_new(&iterator, player_data);
		while ((player = (struct player_datum *)data_iterator_next(&iterator)) != NULL &&
			count < MAXIMUM_REPORTED_PLAYERS)
		{
			if (!player->quit_out_of_game)
				players[count++] = iterator.datum_index;
		}
		server_json_array_begin(&json, "players");
		for (row = 0; row < count; row++)
		{
			char name[NUMBEROF(player->name) + 1];
			long won = game_engine_did_player_win(players[row]);
			const struct game_statistics *statistics;

			player = player_get(players[row]);
			if (won != NONE && won)
			{
				winner = teams ? player->team_index : players[row];
				winning_row = row;
			}
			statistics = &player->statistics;
			match_report_name(name, player);
			server_json_object_begin(&json, NULL);
			server_json_string(&json, "name", name);
			server_json_integer(&json, "team", teams ? (long long)player->team_index : -1);
			server_json_integer(&json, "score", match_report_score(individual_score(players[row])));
			server_json_integer(&json, "kills", statistics->kills[0]);
			server_json_integer(&json, "deaths", statistics->deaths);
			server_json_integer(&json, "assists", statistics->assists[0]);
			server_json_string(&json, "result", won == NONE ? "tied" : won ? "won" : "lost");
			server_json_boolean(&json, "bot", bots_machine_is_bot(player->network_player_data.machine_index));
			server_json_integer(&json, "local", player->local_player_index);
			server_json_object_begin(&json, "stats");
			match_stats_player(&json, players, count, row, statistics->kills[0], statistics->deaths,
				statistics->suicides, statistics->friendly_fire_kills, teams);
			match_report_mode(&json, engine, &statistics->multiplayer_statistics);
			server_json_object_end(&json);
			server_json_object_end(&json);
		}
		server_json_array_end(&json);
		match_stats_lead(&json, teams, match_report.cut_short, winner, winning_row);
	}
	server_json_object_end(&json);
	if (!json.failed)
		match_report_send(server_json_text(&json));
	server_json_free(&json);
}

void match_report_cut_short(
	void)
{
	match_report.cut_short = TRUE;
}

/* A host's map this machine does not have: the page is told once the host has
named it for MAP_WAIT_MILLISECONDS, and fetches it. A server between games
names its default map for a moment before the next game's, which must not cost
the player the match. TRUE while the host's word is to be let go by */
boolean match_report_map_waits(
	char const *map_name,
	boolean known)
{
	char const *name = tag_name_strip_path(map_name);
	char path[256];
	HANDLE file;

	if (!known && name[0] && !mcc_level_name(map_name) && !custom_edition_level_name(map_name))
	{
		snprintf(path, sizeof(path), "%s%s.map", cache_files_map_directory(), name);
		file = CreateFileA(path, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
		if (file == INVALID_HANDLE_VALUE)
		{
			if (strcmp(map_wait.name, name))
			{
				snprintf(map_wait.name, sizeof(map_wait.name), "%s", name);
				map_wait.since = system_milliseconds();
			}
			return TRUE;
		}
		CloseHandle(file);
	}
	map_wait.name[0] = 0;

	return FALSE;
}

static void match_report_map_wait_update(
	void)
{
	struct server_json json;

	if (!map_wait.name[0] || system_milliseconds() - map_wait.since < MAP_WAIT_MILLISECONDS)
		return;
	server_json_begin(&json);
	server_json_object_begin(&json, NULL);
	server_json_string(&json, "event", "map_missing");
	server_json_string(&json, "map", map_wait.name);
	server_json_object_end(&json);
	if (!json.failed)
		match_report_send(server_json_text(&json));
	server_json_free(&json);
	match_report_set_leave_reason("map_missing");
	map_wait.name[0] = 0;
}

boolean match_report_next_game_wanted(
	void)
{
	return __atomic_exchange_n(&web_shared[_web_next_game], 0, __ATOMIC_RELAXED) != 0;
}

void match_report_update(
	boolean main_menu_loaded)
{
	long now;

	match_report_map_wait_update();
	if (main_menu_loaded)
	{
		/* (the menus, not the lobby between a server's games) */
		if ((match_report.playing || match_report.campaign) &&
			game_connection() != _game_connection_network_client &&
			game_connection() != _game_connection_network_server)
		{
			match_report_send_left();
			csmemset(&match_report, 0, sizeof(match_report));
		}
		return;
	}
	if (!game_in_progress())
		return;
	if (!game_engine_running())
	{
		if (!match_report.campaign && web_shared[_web_scene_mode] == 0)
		{
			match_report.campaign = TRUE;
			match_report_leave_reason[0] = 0;
		}
		return;
	}
	now = game_time_get();
	if (now < match_report.last_time)
		match_report_start();
	if (game_engine_can_score())
	{
		if (!match_report.playing || now != match_report.last_time)
			match_report_observe(now);
		match_report.last_time = now;
		if (!match_report.playing)
		{
			match_report.playing = TRUE;
			match_report_post("started", FALSE);
		}
		match_report.seconds = (real)now / TICKS_PER_SECOND;
		return;
	}
	if (!match_report.playing || match_report.told)
		return;
	if (!match_report.over)
	{
		match_report_observe(match_report.last_time);
		match_report.over = TRUE;
		match_report.over_time = now;
	}
	if (now - match_report.over_time >= SCORES_SETTLE_TICKS || game_engine_showing_postgame())
	{
		/* (include scores received while settling without counting any postgame time) */
		match_report_observe(match_report.last_time);
		match_report.told = TRUE;
		match_report_post("ended", TRUE);
	}
}

#else

void match_report_set_leave_reason(
	char const *reason)
{
	(void)reason;
}

void match_report_cut_short(
	void)
{
}

boolean match_report_map_waits(
	char const *map_name,
	boolean known)
{
	(void)map_name;
	(void)known;
	return FALSE;
}

boolean match_report_next_game_wanted(
	void)
{
	return FALSE;
}

void match_report_update(
	boolean main_menu_loaded)
{
	(void)main_menu_loaded;
}

#endif
