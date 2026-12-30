/*
KILL_FEED_QUEUE.C

Other players' kill lines in the HUD messages (display.kill_feed):
game_engine.c's game_engine_kill_feed_show and hud_messaging.c's
hud_print_kill_feed_message, find_free_hud_message, find_ambient_hud_message
and compare_messages.
*/

#include "harness.h"

#include <limits.h>
#include <wchar.h>

typedef unsigned short word;
#define NUMBEROF(array) ((long)(sizeof(array) / sizeof((array)[0])))

#define MAX_PLAYERS 8

struct player_datum
{
	short local_player_index;
	boolean quit_out_of_game;
	wchar_t name[16];
};

struct data_iterator
{
	long index;
	long datum_index;
};

static struct player_datum players[MAX_PLAYERS];
static long player_ids[MAX_PLAYERS];
static int player_count;
static struct data_array *player_data;
static long now_ticks;
static int kill_feed_setting;
static boolean format_empty;

static long game_time_get(void)
{
	return now_ticks;
}

static int config_boolean(const char *name)
{
	CHECK(!strcmp(name, "display.kill_feed"), "unexpected setting %s", name);
	return kill_feed_setting;
}

/* (the host's say and its AI hint: kill_feed.c and kill_feed_policy.c) */
static boolean network_kill_feed_allowed(void) { return TRUE; }
static boolean network_distributed_player_killed_by_biped(long player_index) { (void)player_index; return FALSE; }

static wchar_t *ustrncpy(wchar_t *destination, wchar_t const *source, long length)
{
	long index;

	for (index = 0; index < length && source[index]; index++)
		destination[index] = source[index];
	for (; index < length; index++)
		destination[index] = 0;
	return destination;
}

static void data_iterator_new(struct data_iterator *iterator, struct data_array *data)
{
	(void)data;
	iterator->index = NONE;
	iterator->datum_index = NONE;
}

static void *data_iterator_next(struct data_iterator *iterator)
{
	if (++iterator->index >= player_count)
	{
		iterator->datum_index = NONE;
		return NULL;
	}
	iterator->datum_index = player_ids[iterator->index];
	return &players[iterator->index];
}

static struct player_datum *find_player(long datum_index)
{
	int index;

	for (index = 0; index < player_count; index++)
	{
		if (player_ids[index] == datum_index)
			return &players[index];
	}
	return NULL;
}

#include "hud_types.inc"

struct hud_messaging_datum_definition
{
	struct hud_message_definition messages[NUMBER_OF_HUD_MESSAGES_PER_DATUM];
	boolean leave_first_line_blank;
};

struct hud_messaging_globals_definition
{
	struct hud_messaging_datum_definition message_data[NUMBER_OF_HUD_MESSAGING_DATUMS];
	byte magic_number;
};

static struct hud_messaging_globals_definition messaging_storage;
static struct hud_messaging_globals_definition *hud_messaging_globals = &messaging_storage;

/* synthetic formatters standing in for ui\multiplayer_game_text 0x4E and 0x4F */
static boolean multiplayer_message_internal(
	long player_index,
	long message,
	long message_data,
	wchar_t *buffer,
	long buffer_size)
{
	struct player_datum *victim = find_player(player_index);
	struct player_datum *killer = find_player(message_data);
	wchar_t const *verb;
	long written = 0;
	long i;

	if (format_empty || !victim || !killer)
	{
		buffer[0] = 0;
		return TRUE;
	}
	if (message == _game_engine_message_killed_by_player)
		verb = L" <- ";
	else if (message == _game_engine_message_killed_by_friendly_fire)
		verb = L" <!- ";
	else
		return FALSE;

	for (i = 0; victim->name[i] && written + 1 < buffer_size; i++)
		buffer[written++] = victim->name[i];
	for (i = 0; verb[i] && written + 1 < buffer_size; i++)
		buffer[written++] = verb[i];
	for (i = 0; killer->name[i] && written + 1 < buffer_size; i++)
		buffer[written++] = killer->name[i];
	buffer[written] = 0;
	return TRUE;
}

#include "under_test.inc"

static int compare_messages_qsort(void const *a, void const *b)
{
	long result = compare_messages(
		(struct hud_message_definition const *)a,
		(struct hud_message_definition const *)b);

	return result < 0 ? -1 : result > 0 ? 1 : 0;
}

static long add_player(short local_player_index, boolean quit, wchar_t const *name)
{
	long id = ((long)(0x8000 + player_count) << 16) | player_count;

	CHECK(player_count < MAX_PLAYERS, "too many players");
	players[player_count].local_player_index = local_player_index;
	players[player_count].quit_out_of_game = quit;
	ustrncpy(players[player_count].name, name, NUMBEROF(players[player_count].name) - 1);
	players[player_count].name[NUMBEROF(players[player_count].name) - 1] = 0;
	player_ids[player_count] = id;
	player_count++;
	return id;
}

static void reset_hud(void)
{
	memset(&messaging_storage, 0, sizeof(messaging_storage));
	now_ticks = 100;
}

static void sort_hud(short local_player_index)
{
	struct hud_messaging_datum_definition *datum =
		&hud_messaging_globals->message_data[local_player_index];

	qsort(
		datum->messages,
		NUMBEROF(datum->messages),
		sizeof(datum->messages[0]),
		compare_messages_qsort);
}

static int valid_count(short local_player_index)
{
	struct hud_messaging_datum_definition *datum =
		&hud_messaging_globals->message_data[local_player_index];
	int count = 0;
	int i;

	for (i = 0; i < NUMBER_OF_HUD_MESSAGES_PER_DATUM; i++)
	{
		if (datum->messages[i].valid)
			count++;
	}
	return count;
}

static int has_text(short local_player_index, wchar_t const *text)
{
	struct hud_messaging_datum_definition *datum =
		&hud_messaging_globals->message_data[local_player_index];
	int i;

	for (i = 0; i < NUMBER_OF_HUD_MESSAGES_PER_DATUM; i++)
	{
		if (datum->messages[i].valid && wcscmp(datum->messages[i].text, text) == 0)
			return 1;
	}
	return 0;
}

static int has_item(short local_player_index, long item_index)
{
	struct hud_messaging_datum_definition *datum =
		&hud_messaging_globals->message_data[local_player_index];
	int i;

	for (i = 0; i < NUMBER_OF_HUD_MESSAGES_PER_DATUM; i++)
	{
		if (datum->messages[i].valid && datum->messages[i].item_definition_index == item_index)
			return 1;
	}
	return 0;
}

int main(int argc, char **argv)
{
	const char *case_name = argc > 1 ? argv[1] : "";

	reset_hud();
	kill_feed_setting = 1;

	CASE("setting-off")
	{
		long local = add_player(0, FALSE, L"Local");
		long a = add_player(NONE, FALSE, L"Alpha");
		long b = add_player(NONE, FALSE, L"Bravo");

		(void)local;
		kill_feed_setting = 0;
		game_engine_kill_feed_show(a, b, _game_engine_message_killed_by_player);
		game_engine_kill_feed_show(a, b, _game_engine_message_killed_by_friendly_fire);
		CHECK(valid_count(0) == 0, "printed %d lines with display.kill_feed off", valid_count(0));
	}
	CASE("other-kill-and-betrayal")
	{
		long local = add_player(0, FALSE, L"Local");
		long a = add_player(NONE, FALSE, L"Alpha");
		long b = add_player(NONE, FALSE, L"Bravo");

		(void)local;
		game_engine_kill_feed_show(a, b, _game_engine_message_killed_by_player);
		now_ticks++;
		game_engine_kill_feed_show(b, a, _game_engine_message_killed_by_friendly_fire);
		now_ticks++;
		/* a map without the text: no empty line */
		format_empty = TRUE;
		game_engine_kill_feed_show(a, b, _game_engine_message_killed_by_player);
		format_empty = FALSE;
		CHECK(valid_count(0) == 2, "expected 2 lines, got %d", valid_count(0));
		CHECK(has_text(0, L"Bravo <- Alpha"), "missing kill line");
		CHECK(has_text(0, L"Alpha <!- Bravo"), "missing betrayal line");
	}
	CASE("split-screen")
	{
		long p0 = add_player(0, FALSE, L"P0");
		long p1 = add_player(1, FALSE, L"P1");
		long p2_quit = add_player(2, TRUE, L"P2");
		long r0 = add_player(NONE, FALSE, L"R0");
		long r1 = add_player(NONE, FALSE, L"R1");

		(void)p2_quit;
		/* remote vs remote: both active local players see it, quit local player does not */
		game_engine_kill_feed_show(r0, r1, _game_engine_message_killed_by_player);
		CHECK(valid_count(0) == 1 && has_text(0, L"R1 <- R0"), "p0 missing remote kill");
		CHECK(valid_count(1) == 1 && has_text(1, L"R1 <- R0"), "p1 missing remote kill");
		CHECK(valid_count(2) == 0, "quit local player got a kill line");

		/* p0 kills r1: p0 is killer (excluded), p1 sees it */
		reset_hud();
		game_engine_kill_feed_show(p0, r1, _game_engine_message_killed_by_player);
		CHECK(valid_count(0) == 0, "killer got duplicate ambient line");
		CHECK(valid_count(1) == 1 && has_text(1, L"R1 <- P0"), "uninvolved split-screen player missed line");

		/* r0 kills p0: p0 is victim (excluded), p1 sees it */
		reset_hud();
		game_engine_kill_feed_show(r0, p0, _game_engine_message_killed_by_player);
		CHECK(valid_count(0) == 0, "victim got duplicate ambient line");
		CHECK(valid_count(1) == 1 && has_text(1, L"P0 <- R0"), "uninvolved split-screen player missed line");

		/* p0 kills p1: both involved, neither gets an ambient line */
		reset_hud();
		game_engine_kill_feed_show(p0, p1, _game_engine_message_killed_by_player);
		CHECK(valid_count(0) == 0 && valid_count(1) == 0, "involved split-screen players got ambient lines");
	}
	CASE("cap-at-two")
	{
		/* 5 rapid kills including two in the same tick: only the 2 newest stay */
		hud_print_kill_feed_message(0, L"K1");
		now_ticks++;
		hud_print_kill_feed_message(0, L"K2");
		now_ticks++;
		hud_print_kill_feed_message(0, L"K3");
		hud_print_kill_feed_message(0, L"K4");
		now_ticks++;
		hud_print_kill_feed_message(0, L"K5");

		CHECK(valid_count(0) == 2,
			"expected 2 ambient lines, got %d", valid_count(0));
		CHECK(has_text(0, L"K4") && has_text(0, L"K5") && !has_text(0, L"K3"),
			"expected newest two ambient kills (K4, K5)");
	}
	CASE("own-messages-win-eviction")
	{
		/* 2 own lines (one message, one pickup) survive a flood of ambient kills */
		hud_print_message(0, L"OwnKill");
		now_ticks++;
		hud_add_item_message(0, 42, 2, 0);
		now_ticks++;
		hud_print_kill_feed_message(0, L"A1");
		now_ticks++;
		hud_print_kill_feed_message(0, L"A2");
		now_ticks++;
		hud_print_kill_feed_message(0, L"A3");
		now_ticks++;
		hud_print_kill_feed_message(0, L"A4");
		CHECK(has_text(0, L"OwnKill") && has_item(0, 42), "ambient kills evicted own messages");
		CHECK(has_text(0, L"A3") && has_text(0, L"A4"), "wrong ambient kills kept");

		/* 3rd own line evicts oldest ambient (A3), keeping OwnKill, pickup 42, and A4 */
		now_ticks++;
		hud_print_message(0, L"OwnObj");
		CHECK(has_text(0, L"OwnKill") && has_item(0, 42) && has_text(0, L"OwnObj"),
			"own line evicted another own line instead of ambient");
		CHECK(has_text(0, L"A4") && !has_text(0, L"A3"), "oldest ambient was not evicted first");

		/* another ambient replaces the single ambient slot without touching the 3 own lines */
		now_ticks++;
		hud_print_kill_feed_message(0, L"A5");
		CHECK(has_text(0, L"OwnKill") && has_item(0, 42) && has_text(0, L"OwnObj") && has_text(0, L"A5"),
			"ambient kill evicted one of 3 own lines");

		/* 4th own line evicts the last ambient; further ambient kills are dropped */
		now_ticks++;
		hud_print_message(0, L"OwnTime");
		now_ticks++;
		hud_print_kill_feed_message(0, L"A6");
		CHECK(has_text(0, L"OwnKill") && has_item(0, 42) &&
			has_text(0, L"OwnObj") && has_text(0, L"OwnTime") && !has_text(0, L"A6"),
			"ambient kill evicted an own message when all 4 slots were own");
	}
	CASE("own-messages-win-display")
	{
		struct hud_messaging_datum_definition *datum = &hud_messaging_globals->message_data[0];

		/* older own message vs two newer ambient kills: own stays at index 0
		so even split-screen + state prompt (maximum_message_count == 2) shows it */
		hud_print_message(0, L"OwnOld");
		now_ticks += 10;
		hud_print_kill_feed_message(0, L"Amb1");
		now_ticks += 10;
		hud_print_kill_feed_message(0, L"Amb2");
		sort_hud(0);
		CHECK(datum->messages[0].valid && wcscmp(datum->messages[0].text, L"OwnOld") == 0,
			"newer ambient kill pushed older own message below slot 0");
		CHECK(datum->messages[1].valid && wcscmp(datum->messages[1].text, L"Amb2") == 0,
			"newest ambient kill should be slot 1");
		CHECK(datum->messages[2].valid && wcscmp(datum->messages[2].text, L"Amb1") == 0,
			"older ambient kill should be slot 2");
		CHECK(!datum->messages[3].valid, "empty slot should sort last");

		/* two older own messages + two newer ambient kills: both own fill top 2 slots */
		now_ticks = 105;
		hud_print_message(0, L"OwnSecond");
		sort_hud(0);
		CHECK(datum->messages[0].valid && wcscmp(datum->messages[0].text, L"OwnSecond") == 0,
			"newest own message should be slot 0");
		CHECK(datum->messages[1].valid && wcscmp(datum->messages[1].text, L"OwnOld") == 0,
			"older own message pushed past slot 1 by newer ambient kills");
	}
	CASE("pickup-after-kill-counts-from-none")
	{
		struct hud_messaging_datum_definition *datum = &hud_messaging_globals->message_data[0];
		int slot, found = 0;

		/* a pickup in every slot, then all of them gone */
		for (slot = 0; slot < NUMBER_OF_HUD_MESSAGES_PER_DATUM; slot++)
			hud_add_item_message(0, 50 + slot, 32, 0);
		for (slot = 0; slot < NUMBER_OF_HUD_MESSAGES_PER_DATUM; slot++)
			datum->messages[slot].valid = FALSE;
		for (slot = 0; slot < NUMBER_OF_HUD_MESSAGES_PER_DATUM / 2; slot++)
		{
			now_ticks++;
			hud_print_kill_feed_message(0, slot ? L"K2" : L"K1");
		}
		for (slot = 0; slot < NUMBER_OF_HUD_MESSAGES_PER_DATUM / 2; slot++)
		{
			now_ticks++;
			hud_print_message(0, slot ? L"Own2" : L"Own1");
		}
		now_ticks++;
		hud_add_item_message(0, 43, 1, 0);
		for (slot = 0; slot < NUMBER_OF_HUD_MESSAGES_PER_DATUM; slot++)
		{
			if (datum->messages[slot].valid && datum->messages[slot].item_definition_index == 43)
			{
				found = 1;
				CHECK(datum->messages[slot].quantity == 1, "one pickup shown as %d", (int)datum->messages[slot].quantity);
			}
		}
		CHECK(found, "the pickup was not shown");
	}

	return 0;
}
