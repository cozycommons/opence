/*
WEB_MAIN.C

The web build's entry point, and the WebAssembly memory's layout.

main runs on a thread of its own (Emscripten's PROXY_TO_PTHREAD), where it
may block as the game does. It mounts the site's Origin Private File System,
where the page put the game's maps folder (port/web/site/xiso-worker.js) and
where the saved games and config.toml are kept, at /data; then it starts the
game (shell_xbox.c's main, renamed halo_game_main by tools/web_build.py).
*/

#include <emscripten.h>
#include <emscripten/wasmfs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "web_shared.h"
#include "web_memory.h"
#include "../../linux/include/frame_costs.h"

int halo_game_main(void);
/* web_net.c: the arguments, for posix_command_line_argument */
void web_net_arguments(int count, char **values);
/* web_library.js: a line for the page (kind 0 a status, 2 an invite link, 3 a
fatal error) */
void web_js_post(int kind, const char *text);

/* ---------- what the page reads and writes (web_shared.h) */

volatile int32_t web_shared[WEB_SHARED_WORDS] = { [_web_frame_ring_size] = WEB_FRAME_RING };

EMSCRIPTEN_KEEPALIVE volatile int32_t *web_state(void)
{
	return web_shared;
}

/* One page caller requests a save, then polls between frames. Waiting on
the browser thread would block work the game worker needs from the page. */
enum web_checkpoint_state
{
	checkpoint_failed = 0,
	checkpoint_saved = 1,
	checkpoint_unneeded = 2,
	checkpoint_idle,
	checkpoint_requested
};

static int checkpoint_state = checkpoint_idle;

EMSCRIPTEN_KEEPALIVE int cozy_save_checkpoint(void)
{
	int state = __atomic_load_n(&checkpoint_state, __ATOMIC_ACQUIRE);

	if (state == checkpoint_requested)
		return 0;
	if (state == checkpoint_idle)
	{
		__atomic_store_n(&checkpoint_state, checkpoint_requested, __ATOMIC_RELEASE);
		return 0;
	}
	__atomic_store_n(&checkpoint_state, checkpoint_idle, __ATOMIC_RELEASE);
	return state;
}

/* Includes an unread result, even if the worker finished between page calls. */
EMSCRIPTEN_KEEPALIVE int cozy_save_checkpoint_pending(void)
{
	return __atomic_load_n(&checkpoint_state, __ATOMIC_ACQUIRE) != checkpoint_idle;
}

void web_checkpoint_update(int (*save)(void))
{
	if (__atomic_load_n(&checkpoint_state, __ATOMIC_ACQUIRE) == checkpoint_requested)
	{
		int result = save();

		__atomic_store_n(&checkpoint_state, result, __ATOMIC_RELEASE);
	}
}

/* web_library.js: the browser's time of the frame being drawn, and the time
since its callback began, in milliseconds (0 outside one) */
double web_js_frame_time(void);
double web_js_frame_work(void);
/* web_library.js: how long after that time its callback began (-1 unknown) */
double web_js_frame_late(void);

void web_frame_shown(void)
{
	uint32_t frame = (uint32_t)__atomic_load_n(&web_shared[_web_frames_shown], __ATOMIC_RELAXED);
	uint32_t slot = _web_frame_ring + frame % WEB_FRAME_RING * 2;

	__atomic_store_n(&web_shared[slot], (int32_t)(uint32_t)(uint64_t)(web_js_frame_time() * 1000.0), __ATOMIC_RELAXED);
	__atomic_store_n(&web_shared[slot + 1], (int32_t)(web_js_frame_work() * 1000.0), __ATOMIC_RELAXED);
	__atomic_store_n(&web_shared[_web_frames_shown], (int32_t)(frame + 1), __ATOMIC_RELEASE);
#ifdef HALO_FRAME_COSTS
	frame_costs_shown(frame, web_js_frame_time(), web_js_frame_late());
#endif
}

/* ---------- start */

/* a setting from the browser, unless the page's arguments gave it */
static void set_default(const char *name, const char *value)
{
	setenv(name, value, 0);
}

int main(int argc, char **argv)
{
	backend_t opfs;
	int index;

	/* --NAME=value arguments from the page (port/web/site/app.js) become
	environment variables, which come before config.toml
	(port/linux/src/port_config.c); the others are the command line's */
	for (index = 1; index < argc; index++)
	{
		const char *equals = strchr(argv[index], '=');

		if (!strncmp(argv[index], "--", 2) && equals && equals - argv[index] - 2 < 128)
		{
			char name[128];
			size_t length = (size_t)(equals - argv[index] - 2);

			memcpy(name, argv[index] + 2, length);
			name[length] = '\0';
			setenv(name, equals + 1, 1);
		}
	}

	opfs = wasmfs_create_opfs_backend();
	if (!opfs || wasmfs_create_directory("/data", 0777, opfs) != 0)
	{
		web_js_post(3, "The browser's private storage (OPFS) cannot be opened.");
		return EXIT_FAILURE;
	}
	mkdir("/data/save", 0777);

	set_default("HALO_DATA_ROOT", "/data");
	set_default("HALO_SAVE_ROOT", "/data/save");
	/* the canvas fills the page, which the page's own button takes
	fullscreen (a page may only do so from a click) */
	set_default("HALO_DISPLAY_MODE", "windowed");
	web_memory_initialize();
	/* (an invite link among them is joined: port/linux/src/p2p.c) */
	web_net_arguments(argc, argv);
	web_js_post(0, "starting");
	return halo_game_main();
}
