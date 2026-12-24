/*
MATCH_STATS.C

Only the host's statistics count streaks. The killing blows this machine
saw account separately for opponents and damage.
*/

#ifdef HALO_WEB

#include "match_stats.h"
#include "../src/server_json.h"

#include <string.h>

static const struct
{
	const char *tag;
	const char *name;
	int vehicle;
} causes[] =
{
	{ "weapons\\*\\melee", "melee", 0 },
	{ "weapons\\pistol\\bullet", "pistol", 0 },
	{ "weapons\\assault rifle\\bullet", "assault_rifle", 0 },
	{ "weapons\\shotgun\\pellet", "shotgun", 0 },
	{ "weapons\\sniper rifle\\sniper bullet", "sniper_rifle", 0 },
	{ "weapons\\rocket launcher\\explosion", "rocket_launcher", 0 },
	{ "weapons\\needler\\*", "needler", 0 },
	{ "weapons\\plasma pistol\\bolt", "plasma_pistol", 0 },
	{ "weapons\\plasma rifle\\bolt", "plasma_rifle", 0 },
	{ "weapons\\plasma rifle\\*charged bolt", "charged_plasma", 0 },
	{ "weapons\\flamethrower\\*", "flamethrower", 0 },
	{ "weapons\\frag grenade\\explosion", "frag_grenade", 0 },
	{ "weapons\\plasma grenade\\explosion", "plasma_grenade", 0 },
	{ "vehicles\\scorpion\\shell explosion", "scorpion_shell", 1 },
	{ "vehicles\\scorpion\\bullet", "scorpion_gun", 1 },
	{ "vehicles\\warthog\\bullet", "warthog", 1 },
	{ "vehicles\\ghost\\ghost bolt", "ghost", 1 },
	{ "globals\\vehicle_collision", "run_over", 1 },
	{ "globals\\falling", "falling", 0 },
	{ "vehicles\\*", "vehicle", 1 },
	{ "*", "other", 0 }
};

enum { CAUSE_COUNT = sizeof(causes) / sizeof(causes[0]) };

struct match_player
{
	long index;
	int from_start;
	int kills, deaths, best, missed_calls;
	int doubles, triples, killtaculars, sprees, riots;
	long unit, born, longest;
	int credited, died, betrayed, self;
	int cause[CAUSE_COUNT], vehicles;
	int beat[MATCH_SLOTS];
	int departed_victim, departed_killer;
};

static struct
{
	int rate, late;
	long leader, since;
	struct match_player players[MATCH_SLOTS];
} match;

static int maximum(int a, int b)
{
	return a > b ? a : b;
}

void match_stats_start(int ticks_per_second, int late)
{
	int i;

	memset(&match, 0, sizeof(match));
	match.rate = ticks_per_second;
	match.late = late;
	match.leader = -1;
	for (i = 0; i < MATCH_SLOTS; i++)
		match.players[i].index = -1;
}

static int slot(long index)
{
	return (int)(index & 0xffff);
}

void match_stats_join(long player, int from_start)
{
	int i, n = slot(player);
	struct match_player *p = &match.players[n];

	/* (the old occupant can still be someone's most frequent opponent) */
	if (p->index != -1)
	{
		for (i = 0; i < MATCH_SLOTS; i++)
		{
			struct match_player *other = &match.players[i];

			other->departed_victim = maximum(other->departed_victim, other->beat[n]);
			other->departed_killer = maximum(other->departed_killer, p->beat[i]);
			other->beat[n] = 0;
		}
	}
	memset(p, 0, sizeof(*p));
	p->index = player;
	p->unit = -1;
	p->from_start = from_start;
}

static struct match_player *participant(long player)
{
	struct match_player *p = &match.players[slot(player)];

	if (p->index != player)
		match_stats_join(player, 1);
	return p;
}

void match_stats_streak(long player, int kills, int deaths, int row, int multiple)
{
	struct match_player *p = participant(player);
	int delta = kills - p->kills;
	int i;

	if (!p->from_start || (delta == 0 && deaths == p->deaths))
		return;
	/* (a death between updates can have erased a whole run) */
	if (delta < 0 || deaths < p->deaths || delta > row)
		p->best = -1;
	if (p->best >= 0)
		p->best = maximum(p->best, row);
	/* (only the last group of rapid kills survives in a snapshot) */
	if (delta > multiple && (delta - multiple > 1 || row != delta || !multiple))
		p->missed_calls = 1;
	for (i = delta - 1; i >= 0 && !p->missed_calls; i--)
	{
		int spree = row - i;
		int multi = maximum(1, multiple - i);

		if (multi >= 4)
			p->killtaculars++;
		else if (multi == 3)
			p->triples++;
		else if (multi == 2)
			p->doubles++;
		else if (spree == 5)
			p->sprees++;
		else if (spree >= 10 && spree % 5 == 0)
			p->riots++;
	}
	p->kills = kills;
	p->deaths = deaths;
}

void match_stats_life(long player, long unit, long now)
{
	struct match_player *p = participant(player);

	if (p->unit != -1)
		p->longest = maximum(p->longest, now - p->born);
	if (p->unit != unit)
	{
		p->unit = unit;
		p->born = now;
	}
}

static int damage_cause(const char *tag)
{
	int i;
	size_t length = tag ? strlen(tag) : 0;

	for (i = 0; i < CAUSE_COUNT - 1 && tag; i++)
	{
		const char *pattern = causes[i].tag;
		const char *star = strchr(pattern, '*');

		if (star)
		{
			size_t prefix = star - pattern;
			size_t suffix = strlen(star + 1);

			if (length >= prefix + suffix && !strncmp(tag, pattern, prefix) &&
				!strcmp(tag + length - suffix, star + 1))
				return i;
		}
		else if (!strcmp(tag, pattern))
			return i;
	}
	return CAUSE_COUNT - 1;
}

const char *match_stats_cause(const char *damage)
{
	return causes[damage_cause(damage)].name;
}

void match_stats_kill(long killer, long victim, int friendly, const char *damage, long now)
{
	struct match_player *p;
	int cause;

	match_stats_life(victim, -1, now);
	participant(victim)->died++;
	if (killer == -1)
		return;
	p = participant(killer);
	if (killer == victim)
	{
		p->self++;
		return;
	}
	if (friendly)
	{
		p->betrayed++;
		return;
	}
	p->credited++;
	p->beat[slot(victim)]++;
	cause = damage_cause(damage);
	p->cause[cause]++;
	p->vehicles += causes[cause].vehicle;
}

void match_stats_scores(const struct match_score *scores, int count, long now)
{
	long leader = -1;
	long best = 0;
	int i;

	for (i = 0; i < count; i++)
	{
		if (!i || scores[i].score > best)
		{
			best = scores[i].score;
			leader = scores[i].player;
		}
		else if (scores[i].score == best)
			leader = -1;
	}
	if (count < 2 && best <= 0)
		leader = -1;
	if (leader != match.leader)
	{
		match.leader = leader;
		match.since = now;
	}
}

static int position(const long *players, int count, long player)
{
	int i;

	for (i = 0; i < count; i++)
		if (players[i] == player)
			return i;
	return -1;
}

void match_stats_lead(struct server_json *json, int teams, int cut_short, long winner, int row)
{
	/* (lives and team race can give the game to someone else) */
	if (cut_short || match.late || match.leader == -1 || match.leader != winner)
		return;
	server_json_object_begin(json, "lead_for_good");
	server_json_integer(json, "seconds", match.since / match.rate);
	server_json_integer(json, teams ? "team" : "player", teams ? winner : row);
	server_json_object_end(json);
}

static void opponent(struct server_json *json, const long *players, int count, int n, int beaten)
{
	struct match_player *p = &match.players[n];
	int most = beaten ? p->departed_killer : p->departed_victim;
	long player = -1;
	int i, index;

	for (i = 0; i < MATCH_SLOTS; i++)
	{
		int kills = beaten ? match.players[i].beat[n] : p->beat[i];

		if (kills > most)
		{
			most = kills;
			player = match.players[i].index;
		}
		else if (kills == most)
			player = -1;
	}
	index = position(players, count, player);
	if (index == -1)
		return;
	server_json_object_begin(json, beaten ? "beaten_most_by" : "beat_most");
	server_json_integer(json, "player", index);
	server_json_integer(json, "kills", most);
	server_json_object_end(json);
}

static void write_causes(struct server_json *json, const struct match_player *p)
{
	int i, j, order[CAUSE_COUNT], count = 0;

	for (i = 0; i < CAUSE_COUNT; i++)
	{
		if (!p->cause[i])
			continue;
		for (j = count; j && p->cause[order[j - 1]] < p->cause[i]; j--)
			order[j] = order[j - 1];
		order[j] = i;
		count++;
	}
	server_json_array_begin(json, "causes");
	for (i = 0; i < count; i++)
	{
		server_json_object_begin(json, NULL);
		server_json_string(json, "cause", causes[order[i]].name);
		server_json_integer(json, "kills", p->cause[order[i]]);
		server_json_object_end(json);
	}
	server_json_array_end(json);
	server_json_integer(json, "vehicle_kills", p->vehicles);
}

void match_stats_player(struct server_json *json, const long *players, int count, int index,
	int kills, int deaths, int suicides, int friendly, int teams)
{
	long player = players[index];
	struct match_player *p = participant(player);

	if (p->from_start && p->best >= 0 && p->kills == kills)
	{
		server_json_integer(json, "best_spree", p->best);
		if (!p->missed_calls)
		{
			server_json_object_begin(json, "calls");
			server_json_integer(json, "double_kill", p->doubles);
			server_json_integer(json, "triple_kill", p->triples);
			server_json_integer(json, "killtacular", p->killtaculars);
			server_json_integer(json, "killing_spree", p->sprees);
			server_json_integer(json, "running_riot", p->riots);
			server_json_object_end(json);
		}
	}
	server_json_integer(json, "suicides", suicides);
	/* (a suicide can itself have been credited as friendly fire) */
	if (!teams || !friendly)
		server_json_integer(json, "team_kills", 0);
	else if (p->self + p->betrayed == friendly)
		server_json_integer(json, "team_kills", p->betrayed);
	else if (!suicides)
		server_json_integer(json, "team_kills", friendly);
	if (p->from_start && p->died == deaths)
		server_json_integer(json, "longest_life", p->longest / match.rate);
	if (p->credited == kills)
	{
		opponent(json, players, count, slot(player), 0);
		write_causes(json, p);
	}
	if (p->died == deaths)
		opponent(json, players, count, slot(player), 1);
}

void match_stats_ctf(struct server_json *json, int grabs, int returns, int captures)
{
	server_json_object_begin(json, "ctf");
	server_json_integer(json, "grabs", grabs);
	server_json_integer(json, "returns", returns);
	server_json_integer(json, "captures", captures);
	server_json_object_end(json);
}

void match_stats_oddball(struct server_json *json, int ticks, int carrier_kills, int as_carrier)
{
	server_json_object_begin(json, "oddball");
	server_json_integer(json, "ball_seconds", ticks / match.rate);
	server_json_integer(json, "carrier_kills", carrier_kills);
	server_json_integer(json, "kills_as_carrier", as_carrier);
	server_json_object_end(json);
}

void match_stats_king(struct server_json *json, int ticks)
{
	server_json_object_begin(json, "king");
	server_json_integer(json, "hill_seconds", ticks / match.rate);
	server_json_object_end(json);
}

void match_stats_race(struct server_json *json, int laps, int best_ticks)
{
	server_json_object_begin(json, "race");
	server_json_integer(json, "laps", laps);
	if (laps > 0 && best_ticks >= 0)
		server_json_real(json, "best_lap", ((best_ticks * 100 + match.rate / 2) / match.rate) / 100.0);
	server_json_object_end(json);
}

#endif
