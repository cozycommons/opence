/*
WEB_SHARED.H

The words of the game's memory the page reads and writes itself
(port/web/site/app.js, touch.js): the WebAssembly memory is shared, so the
page's thread sees them as the game's threads do, without a message. The
page finds them with web_state (web_main.c) and knows them by these indices,
32-bit words each: change them together.
*/

#ifndef WEB_SHARED_H
#define WEB_SHARED_H

#include <stdint.h>

enum
{
	/* the game's: the frames shown so far (the page says it is loading while
	they stand still) */
	_web_frames_shown = 0,
	/* the game's, for the touch controls: touch_input.c's _touch_scene_*
	bits, port 0's rumble (0, or 64 to 255), and the game control on each of
	the 16 controller buttons with a count of their changes */
	_web_touch_scene = 1,
	_web_touch_rumble = 2,
	_web_touch_bindings_serial = 3,
	_web_touch_bindings = 4,
	/* the page's: the controller state the touch controls make (the SDL
	axes left x and y, right x and y, the left and right triggers, then
	the SDL button bits), a count of presses of each input (the 15 buttons,
	then the triggers), and the view's swipe and the gyroscope's turn since
	the game last read them, in 1/256 of a logical pixel */
	_web_touch_state = 20,
	_web_touch_presses = 27,
	_web_touch_look = 44,
	/* the game's: whether it wants the mouse for the aim (its relative mode,
	platform_mouse_capture): the page asks for the pointer lock itself on a
	click (app.js), as a request from the game's thread, which reaches the
	page outside the click, is refused once the player has let it go */
	_web_mouse_wanted = 48,
	/* the page's: the button the player chose in the dialog the game asked
	for (platform_ask: web_library.js's web_js_ask), -1 while it waits */
	_web_answer = 49,
	_web_has_touchscreen = 50, /* the page's touchscreen capability */
	_web_touch_target_frame = 51,
	_web_touch_target_weapon = 52,
	_web_touch_stronger_assist = 53,
	_web_touch_zoom_levels = 54,
	/* the game's, for the page's frame statistics: the size of the ring that
	follows (0 in an older halo.wasm), then two words a frame, at the count of
	frames shown modulo the size: the browser's time of the frame and the time
	the game took over it, both in microseconds (the first wraps) */
	_web_frame_ring_size = 55,
	_web_frame_ring = 56,
	WEB_FRAME_RING = 256,
	/* the page's: set to start a local game's next round from its scores
	(network_test.c), which sets it back to 0 */
	_web_next_game = _web_frame_ring + WEB_FRAME_RING * 2,
	/* the page's: set to stop the frame costs being recorded (frame_costs.h) */
	_web_frame_costs_off = _web_next_game + 1,
	/* the game's: the address of the frame costs' ring (0 in an older
	halo.wasm), of WEB_FRAME_RING records of WEB_FRAME_COST_WORDS words
	(web_frame_costs.c), the count of the frames recorded, and whether the
	browser times the GPU */
	_web_frame_costs = _web_frame_costs_off + 1,
	_web_frame_cost_words = _web_frame_costs + 1,
	_web_frame_costs_recorded = _web_frame_cost_words + 1,
	_web_gpu_timed = _web_frame_costs_recorded + 1,
	/* the game's: what is played. The gametype (game_engine.h's; 0 the
	campaign), the players, how many of them are bots, those of this machine
	and the map's name, in bytes */
	_web_scene_mode = _web_gpu_timed + 1,
	_web_scene_players = _web_scene_mode + 1,
	_web_scene_bots = _web_scene_players + 1,
	_web_scene_local_players = _web_scene_bots + 1,
	_web_scene_map = _web_scene_local_players + 1,
	WEB_SCENE_MAP_WORDS = 8,
	/* the game's, for a page that measures it: the vertex arrays the
	renderer made and deleted since the game started (they wrap), which a
	page takes at two times to know how many a frame. An older halo.wasm
	has no such words: a page must know which build it reads */
	_web_vertex_arrays_made = _web_scene_map + WEB_SCENE_MAP_WORDS,
	_web_vertex_arrays_deleted = _web_vertex_arrays_made + 1,
	/* and the shaders it compiled, the bytes of their text, and the
	programs it linked, since the game started: a page takes them when the
	game is first playable and again later, and what they grew by was made
	while somebody played */
	_web_shaders_compiled = _web_vertex_arrays_deleted + 1,
	_web_shader_source_bytes = _web_shaders_compiled + 1,
	_web_programs_linked = _web_shader_source_bytes + 1,
	/* the game's, for non-blocking gamepad rumble on the web (xinput_sdl.c ->
	touch.js): WEB_RUMBLE_PORTS slots, WEB_RUMBLE_WORDS words each:
	left (0..65535), right (0..65535), duration_ms, seq (incremented with
	release semantics after storing the first three words) */
	_web_rumble_ports = _web_programs_linked + 1,
	WEB_RUMBLE_PORTS = 4,
	WEB_RUMBLE_WORDS = 4,
	WEB_SHARED_WORDS = _web_rumble_ports + WEB_RUMBLE_PORTS * WEB_RUMBLE_WORDS,
};

enum
{
	_web_rumble_left = 0,
	_web_rumble_right = 1,
	_web_rumble_duration = 2,
	_web_rumble_seq = 3,
};

#define WEB_TOUCH_INPUTS 17

/* a frame's record: its number plus one, the browser's time of it, how late
its callback began (-1 unknown), the GPU's time for it (-1 not measured, -2
not known yet), its events (frame_costs.h's _frame_event_*), the game's tick
and which match it belongs to (0 the menu's); then from WEB_FRAME_COST_TIMES the time of each cost and from
WEB_FRAME_COST_COUNTS each count. Times are microseconds */
enum
{
	_web_cost_frame = 0,
	_web_cost_time = 1,
	_web_cost_late = 2,
	_web_cost_gpu = 3,
	_web_cost_events = 4,
	_web_cost_tick = 5,
	_web_cost_match = 6,
	WEB_FRAME_COST_TIMES = 8,
	WEB_FRAME_COST_COUNTS = 32,
	WEB_FRAME_COST_WORDS = 56,
};

/* the words (web_main.c) */
extern volatile int32_t web_shared[WEB_SHARED_WORDS];

#endif
