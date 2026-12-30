/* A saved game of a build with another game state layout (four script nav
points a player, not 64) is refused, and neither the live game nor the saved
file changes. */
#include "harness.h"

#define HALO_WEB 1
#define NUMBEROF(array) ((long)(sizeof(array) / sizeof((array)[0])))
#define csstrcmp strcmp
#define csstrncpy strncpy
#define match_vassert(file, line, condition, message) CHECK(condition, "the game would stop: %s", message)
#define game_state_note_event(event) ((void)0)
#define error(...) ((void)0)
#define _game_difficulty_level_normal 1
enum { GAME_STATE_CPU_SIZE = 0x4000, GAME_STATE_GPU_SIZE = 0x1000, GAME_STATE_SIZE = GAME_STATE_CPU_SIZE + GAME_STATE_GPU_SIZE };

#include "header.inc"

static struct
{
	void *base_address;
	long cpu_allocation_size, gpu_allocation_size;
	long allocation_size_checksum;
	boolean locked, saved_game_valid;
	long revert_time;
	struct game_state_header *header;
} game_state_globals;

static char temporary[512];
static char const *csprintf(char *buffer, char const *format, ...) { (void)format; buffer[0] = 0; return buffer; }
static long global_scenario_index;
static short player_spawn_count = 1;
static unsigned char live[GAME_STATE_SIZE], file[GAME_STATE_SIZE], before[GAME_STATE_SIZE];
static int loads, saves;

static char const *tag_get_name(long index) { (void)index; return "levels\\a30\\a30"; }
static unsigned long cache_files_get_checksum(void) { return 0x1234; }
static short main_get_difficulty(void) { return 2; }
static void game_difficulty_level_set(short difficulty) { (void)difficulty; }
static void game_state_allocation_record(char const *name, char const *type, long size, boolean gpu) {}
static void game_state_call_before_load_procs(void) { loads++; }
static void game_state_call_after_load_procs(void) {}
static void game_state_save(void) { saves++; }
static boolean game_state_image_valid(void const *image, unsigned long size) { return TRUE; }
static void console_printf(boolean clear, char const *format, ...) {}

#include "crc.inc"

static boolean game_state_read_header_from_persistent_storage(void *header, unsigned long *header_checksum,
	long header_size, long buffer_size, boolean *corrupted)
{
	static unsigned char copy[GAME_STATE_SIZE];
	unsigned long checksum, stored;

	CHECK(buffer_size == GAME_STATE_SIZE, "%ld bytes", buffer_size);
	memcpy(copy, file, sizeof(copy));
	memcpy(header, file, (size_t)header_size);
	stored = *header_checksum;
	((struct game_state_header *)copy)->checksum = 0;
	crc_new(&checksum);
	crc_checksum_buffer(&checksum, copy, sizeof(copy));
	if (corrupted)
		*corrupted = checksum != stored;
	return checksum == stored;
}
static void game_state_read_from_persistent_storage(void *buffer, long size) { memcpy(buffer, file, (size_t)size); }
static boolean game_state_read_core_header(char const *name, void *header, long size)
{
	memcpy(header, file, (size_t)size);
	return TRUE;
}
static void game_state_read_core(char const *name, void *buffer, long size) { memcpy(buffer, file, (size_t)size); }

#include "under_test.inc"

/* a build's allocations, in order: only the nav points' size differs */
static void allocate(long nav_points)
{
	memset(live, 0, sizeof(live));
	memset(&game_state_globals, 0, sizeof(game_state_globals));
	game_state_globals.base_address = live;
	crc_new((unsigned long *)&game_state_globals.allocation_size_checksum);
	game_state_globals.header = game_state_malloc("header", NULL, sizeof(struct game_state_header));
	game_state_malloc("hud messaging", NULL, 0x460);
	game_state_malloc("hud nav points", NULL, 4 * nav_points * NAV_POINT_SIZE);
	game_state_malloc("players", NULL, 0x800);
	game_state_gpu_malloc("lights", NULL, 0x100);
	strcpy(game_state_globals.header->map_name, tag_get_name(0));
	game_state_globals.header->player_count = 1;
	game_state_globals.header->difficulty = 2;
	game_state_globals.header->cache_file_checksum = cache_files_get_checksum();
	game_state_globals.header->allocation_size_checksum = (unsigned long)game_state_globals.allocation_size_checksum;
}

static void save_file(long nav_points)
{
	struct game_state_header *header = (struct game_state_header *)file;
	unsigned long checksum;

	allocate(nav_points);
	memset(live + 0x800, 0x5A, 0x100);
	memcpy(file, live, sizeof(file));
	header->checksum = 0;
	crc_new(&checksum);
	crc_checksum_buffer(&checksum, file, sizeof(file));
	header->checksum = checksum;
	memcpy(before, file, sizeof(before));
}

int main(int argc, char **argv)
{
	char const *case_name = argv[1];
	long saved_points = 0, points = NAV_POINTS;
	boolean taken, corrupted = TRUE;
	short difficulty = 0;
	char name[256];

	CASE("same") saved_points = NAV_POINTS;
	CASE("older") saved_points = 4;
	/* (a page still running the older engine is given a newer save by the cloud) */
	CASE("newer") { saved_points = NAV_POINTS; points = 4; }
	CHECK(saved_points, "no case %s", case_name);
	save_file(saved_points);
	allocate(points);
	taken = saved_points == points;

	/* the menu's Continue */
	CHECK(game_state_test_persistent_storage(name, &difficulty, &corrupted) == taken, "Continue offered: %d", !taken);
	CHECK(!corrupted, "a whole save of another build called corrupt");
	CHECK(taken ? difficulty == 2 && !strcmp(name, tag_get_name(0)) : !name[0], "the save's level is '%s'", name);
	/* the level's start */
	game_state_try_and_load_from_persistent_storage();
	CHECK(loads == taken && saves == taken, "%d loads, %d saves", loads, saves);
	CHECK((live[0x800] == 0x5A) == taken, "the live game %s", taken ? "is not the save's" : "was written over");
	/* a core */
	allocate(points);
	game_state_load_core("core");
	CHECK(loads == 2 * taken, "a core of another build loaded");
	CHECK((live[0x800] == 0x5A) == taken, "the live game after the core");
	/* the page's save before it leaves never publishes such an image */
	CHECK(game_state_web_checkpoint_valid((struct game_state_header *)file) == taken, "the web exit's check");
	CHECK(!memcmp(file, before, sizeof(file)), "the saved file changed");
	return 0;
}
