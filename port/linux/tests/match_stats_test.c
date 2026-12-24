/*
MATCH_STATS_TEST.C

Build with -DHALO_WEB, port/linux/game/match_stats.c and
port/linux/src/server_json.c. No engine, maps or browser needed.
*/

#include "../game/match_stats.h"
#include "../src/server_json.h"

#include <stdio.h>
#include <string.h>

static int failures;
static struct server_json json;
static long players[] = { 0x10003, 0x20001, 0x30007, 0x40002 };

#define CHECK(condition) \
	do \
	{ \
		if (!(condition)) \
		{ \
			printf("FAIL %s:%d: %s in %s\n", __FILE__, __LINE__, #condition, server_json_text(&json)); \
			failures++; \
		} \
	} while (0)

#define HAS(text) (strstr(server_json_text(&json), text) != NULL)

static void begin(void)
{
	server_json_free(&json);
	server_json_begin(&json);
	server_json_object_begin(&json, NULL);
}

static void end(void)
{
	server_json_object_end(&json);
	CHECK(!json.failed && json.depth == 0);
}

static void report(int count, int row, int kills, int deaths, int suicides, int friendly)
{
	begin();
	match_stats_player(&json, players, count, row, kills, deaths, suicides, friendly, 1);
	end();
}

static void test_calls(void)
{
	long a = players[0];
	int i;

	match_stats_start(30, 0);
	match_stats_streak(a, 1, 0, 1, 1);
	match_stats_streak(a, 3, 0, 3, 3);
	match_stats_streak(a, 3, 0, 3, 3);
	match_stats_streak(a, 6, 0, 6, 6);
	report(4, 0, 6, 0, 0, 0);
	CHECK(HAS("\"best_spree\":6,"));
	CHECK(HAS("\"double_kill\":1,\"triple_kill\":1,\"killtacular\":3,\"killing_spree\":0,\"running_riot\":0"));
	match_stats_streak(a, 6, 1, 0, 0);
	match_stats_streak(a, 7, 1, 1, 1);
	report(4, 0, 7, 1, 0, 0);
	CHECK(HAS("\"best_spree\":6,"));
	for (i = 2; i <= 15; i++)
		match_stats_streak(a, 6 + i, 1, i, 1);
	report(4, 0, 21, 1, 0, 0);
	CHECK(HAS("\"best_spree\":15,"));
	CHECK(HAS("\"killing_spree\":1,\"running_riot\":2"));
	match_stats_streak(a, 23, 1, 17, 1);
	report(4, 0, 23, 1, 0, 0);
	CHECK(HAS("\"best_spree\":17,") && !HAS("calls"));
	match_stats_streak(a, 25, 2, 0, 0);
	report(4, 0, 25, 2, 0, 0);
	CHECK(!HAS("best_spree") && !HAS("calls"));
}

static void test_deaths(void)
{
	long a = players[0], b = players[1], c = players[2];

	match_stats_start(30, 0);
	match_stats_life(a, 81, 60);
	match_stats_kill(a, a, 1, "globals\\falling", 360);
	CHECK(!strcmp(match_stats_cause("weapons\\pistol\\bullet"), "pistol") && !strcmp(match_stats_cause(NULL), "other"));
	match_stats_life(a, -1, 600);
	match_stats_life(a, 82, 690);
	match_stats_kill(a, c, 1, "weapons\\pistol\\bullet", 700);
	match_stats_kill(-1, c, 0, NULL, 730);
	match_stats_kill(a, b, 0, "weapons\\pistol\\bullet", 750);
	match_stats_kill(a, b, 0, "vehicles\\scorpion\\shell explosion", 780);
	match_stats_kill(a, c, 0, "vehicles\\scorpion\\shell explosion", 810);
	report(4, 0, 3, 1, 1, 2);
	CHECK(HAS("\"suicides\":1,\"team_kills\":1,\"longest_life\":10,"));
	CHECK(HAS("\"beat_most\":{\"player\":1,\"kills\":2}"));
	CHECK(HAS("\"causes\":[{\"cause\":\"scorpion_shell\",\"kills\":2},{\"cause\":\"pistol\",\"kills\":1}]"));
	CHECK(HAS("\"vehicle_kills\":2") && !HAS("beaten_most_by"));
	report(4, 2, 0, 3, 0, 0);
	CHECK(HAS("\"beaten_most_by\":{\"player\":0,\"kills\":1}"));
	CHECK(HAS("\"causes\":[],\"vehicle_kills\":0"));
	report(4, 1, 0, 3, 0, 0);
	CHECK(!HAS("beaten_most_by") && !HAS("longest_life") && HAS("\"causes\":[]"));
	report(4, 0, 4, 1, 1, 2);
	CHECK(!HAS("beat_most") && !HAS("causes") && !HAS("vehicle_kills") && HAS("longest_life"));
	match_stats_life(a, 82, 1051);
	report(4, 0, 3, 1, 1, 2);
	CHECK(HAS("\"longest_life\":12,"));
}

static void test_opponents(void)
{
	long a = players[0], b = players[1], c = players[2], d = players[3];

	match_stats_start(30, 0);
	match_stats_kill(a, b, 0, "weapons\\needler\\melee", 1);
	match_stats_kill(a, d, 0, "weapons\\plasma rifle\\charged bolt", 2);
	match_stats_kill(c, b, 0, "globals\\vehicle_collision", 3);
	report(4, 0, 2, 0, 0, 0);
	CHECK(!HAS("beat_most") && HAS("melee") && !HAS("needler"));
	report(4, 1, 0, 2, 0, 0);
	CHECK(!HAS("beaten_most_by"));
	report(4, 2, 1, 0, 0, 0);
	CHECK(HAS("\"cause\":\"run_over\"") && HAS("\"vehicle_kills\":1"));
	match_stats_kill(a, d, 0, "weapons\\plasma rifle\\plasma charged bolt", 4);
	match_stats_kill(d, a, 0, "unknown", 5);
	report(4, 3, 1, 2, 0, 0);
	CHECK(HAS("\"cause\":\"other\""));
	report(3, 0, 3, 1, 0, 0);
	CHECK(!HAS("beat_most") && !HAS("beaten_most_by") && HAS("\"charged_plasma\",\"kills\":2"));
	players[3] = 0x50002;
	match_stats_life(players[3], 40, 10);
	report(4, 3, 0, 0, 0, 0);
	CHECK(!HAS("beat_most") && !HAS("beaten_most_by") && HAS("\"causes\":[]"));
	report(4, 0, 3, 1, 0, 0);
	CHECK(!HAS("beat_most") && !HAS("beaten_most_by") && HAS("melee"));
	match_stats_kill(a, b, 0, "vehicles\\ghost\\ghost bolt", 11);
	match_stats_kill(a, b, 0, "vehicles\\warthog\\bullet", 12);
	report(4, 0, 5, 1, 0, 0);
	CHECK(HAS("\"beat_most\":{\"player\":1,\"kills\":3}") && HAS("\"vehicle_kills\":2"));
	players[3] = d;
}

static void lead(int teams, int cut_short)
{
	begin();
	match_stats_lead(&json, teams, cut_short, teams ? 1 : players[3], 3);
	end();
}

static void test_lead_and_join(void)
{
	struct match_score scores[] = { { 0, 1 }, { 1, 0 } };
	int i;

	match_stats_start(30, 0);
	match_stats_scores(scores, 2, 30);
	scores[1].score = 2;
	match_stats_scores(scores, 2, 90);
	scores[0].score = 2;
	match_stats_scores(scores, 2, 120);
	lead(1, 0);
	CHECK(!HAS("lead_for_good"));
	scores[1].score = 3;
	match_stats_scores(scores, 2, 150);
	scores[1].score = 4;
	match_stats_scores(scores, 2, 180);
	lead(1, 0);
	CHECK(HAS("\"lead_for_good\":{\"seconds\":5,\"team\":1}"));
	lead(1, 1);
	CHECK(!HAS("lead_for_good"));
	begin();
	match_stats_lead(&json, 1, 0, 0, 2);
	end();
	CHECK(!HAS("lead_for_good"));
	match_stats_start(30, 1);
	match_stats_join(players[0], 0);
	match_stats_streak(players[0], 5, 0, 5, 1);
	match_stats_life(players[0], 5, 300);
	match_stats_scores(scores, 2, 300);
	lead(1, 0);
	CHECK(!HAS("lead_for_good"));
	report(4, 0, 5, 0, 0, 0);
	CHECK(!HAS("best_spree") && !HAS("calls") && !HAS("longest_life"));
	report(4, 0, 5, 2, 1, 2);
	CHECK(HAS("\"suicides\":1") && !HAS("team_kills"));
	match_stats_life(players[1], 6, 330);
	match_stats_life(players[1], 6, 390);
	report(4, 1, 0, 0, 0, 0);
	CHECK(HAS("\"best_spree\":0,") && HAS("\"longest_life\":2,"));
	match_stats_start(30, 0);
	lead(0, 0);
	CHECK(!HAS("lead_for_good"));
	scores[0].player = players[2];
	scores[1].player = players[3];
	match_stats_scores(scores, 2, 60);
	lead(0, 0);
	CHECK(HAS("\"seconds\":2,\"player\":3"));
	for (i = 0; i < 4; i++)
	{
		match_stats_life(players[i], 100 + i, 30 * i);
		match_stats_life(players[i], 100 + i, 120);
	}
	for (i = 0; i < 4; i++)
	{
		char expected[32];

		report(4, i, 0, 0, 0, 0);
		snprintf(expected, sizeof(expected), "\"longest_life\":%d,", 4 - i);
		CHECK(HAS(expected) && HAS("\"best_spree\":0,") && HAS("\"causes\":[]"));
	}
}

static void test_modes(void)
{
	match_stats_start(30, 0);
	begin();
	match_stats_ctf(&json, 3, 1, 2);
	end();
	CHECK(HAS("\"ctf\":{\"grabs\":3,\"returns\":1,\"captures\":2}"));
	begin();
	match_stats_oddball(&json, 301, 2, 4);
	end();
	CHECK(HAS("\"oddball\":{\"ball_seconds\":10,\"carrier_kills\":2,\"kills_as_carrier\":4}"));
	begin();
	match_stats_king(&json, 120);
	end();
	CHECK(HAS("\"king\":{\"hill_seconds\":4}"));
	begin();
	match_stats_race(&json, 3, 302);
	end();
	CHECK(HAS("\"race\":{\"laps\":3,\"best_lap\":10.07}"));
	begin();
	match_stats_race(&json, 0, 0);
	end();
	CHECK(HAS("\"race\":{\"laps\":0}"));
}

int main(void)
{
	test_calls();
	test_deaths();
	test_opponents();
	test_lead_and_join();
	test_modes();
	server_json_free(&json);
	printf("match stats: %d failures\n", failures);
	return failures != 0;
}
