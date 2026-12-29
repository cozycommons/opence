/* A page save must leave the player where they are, even on write failure. */
#include "harness.h"

#define HALO_WEB 1
#define EMSCRIPTEN_KEEPALIVE
#define GAME_STATE_SIZE 4096
#define game_state_note_event(event) ((void)0)
enum { _scenario_type_solo, _scenario_type_multiplayer, _game_connection_local = 0 };
static struct scenario { int type; } scenario;
static struct game_state_header { unsigned long checksum; } header;
static struct { void *base_address; struct game_state_header *header; boolean saved_game_valid; } game_state_globals;
static int menu, connection, coop, mcc, missing, in_game = 1, level, player_spawn_count = 1;
static int writes, reverts, fail_revert, fail_write;
static double now;
static struct { boolean save_map_completed; } main_globals;
static int playing;
#define emscripten_get_now() now
#define frame_costs_begin() ((void)0)
#define frame_costs_end() ((void)0)
#define emscripten_cancel_main_loop() ((void)0)
#define error(...) ((void)0)
#define main_exit() ((void)0)
static boolean main_loop_iteration(void);
static struct scenario *global_scenario_try_and_get(void) { return missing ? NULL : &scenario; }
static int main_menu_is_loaded(void) { return menu; }
static int main_get_current_solo_level(void) { return level; }
static int game_connection(void) { return connection; }
static int game_in_progress(void) { return in_game; }
static int network_coop_active(void) { return coop; }
static int mcc_cache_tags_loaded(void) { return mcc; }

static void game_state_revert(void)
{
	reverts++;
	if (fail_revert)
		game_state_globals.saved_game_valid = FALSE;
}

static boolean game_state_write_to_persistent_storage(void *buffer, unsigned long *checksum, long size, long bytes)
{
	CHECK(checksum == &header.checksum && bytes == GAME_STATE_SIZE && size == sizeof(header), "wrong checkpoint");
	writes++;
	return !fail_write;
}

#include "under_test.inc"

static boolean main_loop_iteration(void)
{
	if (playing)
	{
		if (main_globals.save_map_completed)
		{
			game_state_globals.saved_game_valid = TRUE;
			main_globals.save_map_completed = FALSE;
		}
		return TRUE;
	}
	CHECK(!cozy_save_checkpoint(), "unexpected result at exit");
	return FALSE;
}

static int nested_save(void)
{
	if (++writes == 1)
		web_checkpoint_update(nested_save);
	return 1;
}

static void request(int result, int expected_reverts, int expected_writes)
{
	reverts = writes = 0;
	CHECK(!cozy_save_checkpoint() && !cozy_save_checkpoint(), "page cannot claim success before the frame");
	CHECK(cozy_save_checkpoint_pending() && !reverts && !writes, "page touched game state");
	web_checkpoint_update(main_save_checkpoint);
	web_checkpoint_update(main_save_checkpoint);
	CHECK(cozy_save_checkpoint_pending(), "result lost before page read it");
	CHECK(cozy_save_checkpoint() == result && !cozy_save_checkpoint_pending(), "wrong result, wanted %d", result);
	CHECK(reverts == expected_reverts && writes == expected_writes, "unexpected revert or write");
}

int main(int argc, char **argv)
{
	const char *case_name = argv[1];

	CASE("autosave")
	{
		playing = main_globals.save_map_completed = TRUE;
		cozy_save_checkpoint();
		main_loop_web_frame();
		main_loop_web_frame();
		CHECK(cozy_save_checkpoint() == 1 && writes == 1, "missed the pending autosave");
		return 0;
	}
	CASE("shutdown")
	{
		main_loop_web_frame();
		CHECK(!cozy_save_checkpoint_pending(), "request stranded at shutdown");
		CHECK(!cozy_save_checkpoint() && !cozy_save_checkpoint_pending(), "accepted after shutdown");
		return 0;
	}
	CASE("reentry")
	{
		cozy_save_checkpoint();
		web_checkpoint_update(nested_save);
		CHECK(writes == 1 && cozy_save_checkpoint() == 1, "nested save ran twice");
		return 0;
	}
	CASE("late")
	{
		cozy_save_checkpoint();
		web_checkpoint_update(main_save_checkpoint);
		now += 5001;
		CHECK(!cozy_save_checkpoint() && !cozy_save_checkpoint_pending(), "old result authorized exit");
		request(2, 0, 0);
		return 0;
	}
	CASE("expired")
	{
		cozy_save_checkpoint();
		now += 5001;
		web_checkpoint_update(nested_save);
		CHECK(!writes && !cozy_save_checkpoint() && !cozy_save_checkpoint_pending(), "late write");
		return 0;
	}
	game_state_globals.header = &header;
	request(2, 0, 0);
	game_state_globals.saved_game_valid = TRUE;
	request(1, 0, 1);
	menu = TRUE;
	request(2, 0, 0);
	menu = FALSE;
	scenario.type = _scenario_type_multiplayer;
	request(2, 0, 0);
	scenario.type = _scenario_type_solo;
	connection = 1;
	request(2, 0, 0);
	connection = 0;
	coop = TRUE;
	request(2, 0, 0);
	coop = FALSE;
	player_spawn_count = 2;
	request(2, 0, 0);
	player_spawn_count = 1;
	level = NONE;
	request(2, 0, 0);
	mcc = TRUE;
	request(1, 0, 1);
	in_game = FALSE;
	request(2, 0, 0);
	in_game = TRUE;
	missing = TRUE;
	request(2, 0, 0);
	missing = FALSE;
	fail_write = TRUE;
	request(0, 0, 1);
	fail_write = FALSE;
	fail_revert = TRUE;
	request(0, 0, 0);
	return 0;
}
