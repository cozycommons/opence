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
#include <unistd.h>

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
	checkpoint_starting,
	checkpoint_requested,
	checkpoint_writing,
	checkpoint_stopped
};

static int checkpoint_state = checkpoint_idle;
/* The page polls for five seconds. Both threads use web_library.js's
common clock. Publish the deadline with the request and keep it unchanged
until the worker releases the result. */
static double checkpoint_deadline;

static int checkpoint_change(int from, int to)
{
	return __atomic_compare_exchange_n(&checkpoint_state, &from, to, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

EMSCRIPTEN_KEEPALIVE int cozy_save_checkpoint(void)
{
	int state = __atomic_load_n(&checkpoint_state, __ATOMIC_ACQUIRE);

	if (state == checkpoint_idle)
	{
		if (checkpoint_change(checkpoint_idle, checkpoint_starting))
		{
			checkpoint_deadline = emscripten_get_now() + 5000.0;
			checkpoint_change(checkpoint_starting, checkpoint_requested);
		}
		return 0;
	}
	if (state == checkpoint_requested && emscripten_get_now() >= checkpoint_deadline)
		checkpoint_change(checkpoint_requested, checkpoint_idle);
	if (state > checkpoint_unneeded)
		return 0;
	/* A caller that timed out may have left a result unread. Never use
	that result to authorize leaving on the next attempt. */
	if (emscripten_get_now() >= checkpoint_deadline)
	{
		checkpoint_change(state, checkpoint_idle);
		return 0;
	}
	return checkpoint_change(state, checkpoint_idle) ? state : 0;
}

/* Includes an unread result, even if the worker finished between page calls. */
EMSCRIPTEN_KEEPALIVE int cozy_save_checkpoint_pending(void)
{
	int state = __atomic_load_n(&checkpoint_state, __ATOMIC_ACQUIRE);

	return state != checkpoint_idle && state != checkpoint_stopped;
}

void web_checkpoint_update(int (*save)(void))
{
	if (!save)
		__atomic_store_n(&checkpoint_state, checkpoint_stopped, __ATOMIC_RELEASE);
	else if (__atomic_load_n(&checkpoint_state, __ATOMIC_ACQUIRE) == checkpoint_requested &&
		checkpoint_change(checkpoint_requested, checkpoint_writing))
	{
		int result = emscripten_get_now() < checkpoint_deadline ? save() : checkpoint_failed;

		checkpoint_change(checkpoint_writing, result);
	}
}

void platform_translate_path(const char *path, char *translated, unsigned long size);

/* Close the complete image before replacing the profile's previous save.
On a short write, quota error or unsupported move, leave that save alone. */
int web_write_checkpoint(const char *path, const void *image, unsigned long size)
{
	char target[1024], temporary[1040];
	FILE *file;
	int written;

	platform_translate_path(path, target, sizeof(target));
	snprintf(temporary, sizeof(temporary), "%s.tmp", target);
	file = fopen(temporary, "wb");
	if (!file)
		return 0;
	written = fwrite(image, 1, size, file) == size && !fflush(file) && !fsync(fileno(file));
	if (!fclose(file) && written && !rename(temporary, target))
		return 1;
	remove(temporary);
	return 0;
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
	int index, result;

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
		web_checkpoint_update(NULL);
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
	result = halo_game_main();
	web_checkpoint_update(NULL);
	return result;
}
