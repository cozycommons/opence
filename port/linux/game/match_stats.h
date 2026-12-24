/*
MATCH_STATS.H

A web match's observations, in game ticks and full player indices. Only
the ended report translates them to seconds and positions in its list.
*/

#ifndef MATCH_STATS_H
#define MATCH_STATS_H

struct server_json;

enum { MATCH_SLOTS = 128 };

struct match_score
{
	long player;
	long score;
};

void match_stats_start(int ticks_per_second, int late);
void match_stats_join(long player, int from_start);
void match_stats_streak(long player, int kills, int deaths, int row, int multiple);
void match_stats_life(long player, long unit, long now);
/* the weapon's name for a damage tag's, "other" when it is none known */
const char *match_stats_cause(const char *damage);
void match_stats_kill(long killer, long victim, int friendly, const char *damage, long now);
void match_stats_scores(const struct match_score *scores, int count, long now);
void match_stats_lead(struct server_json *json, int teams, int cut_short, long winner, int row);
void match_stats_player(struct server_json *json, const long *players, int count, int index,
	int kills, int deaths, int suicides, int friendly, int teams);
void match_stats_ctf(struct server_json *json, int grabs, int returns, int captures);
void match_stats_oddball(struct server_json *json, int ticks, int carrier_kills, int as_carrier);
void match_stats_king(struct server_json *json, int ticks);
void match_stats_race(struct server_json *json, int laps, int best_ticks);

#endif
