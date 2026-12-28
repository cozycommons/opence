/*
FRAME_COSTS.H

Where each frame's time goes, for the web page's frame statistics
(port/web/src/web_frame_costs.c): the time since the last change of section
is added to the section left, so that a frame's sections add up to its work
and none counts another's. Only the game's thread records.

The other builds, and the profiling build, compile this to nothing.
*/

#ifndef __FRAME_COSTS_H
#define __FRAME_COSTS_H

#if defined(HALO_WEB) && !defined(HALO_PROFILE)
#define HALO_FRAME_COSTS
#endif

/* the page knows these by their order (web_shared.h): add at the end */
enum frame_cost
{
	_frame_cost_other = 0,
	_frame_cost_input,
	_frame_cost_network,
	_frame_cost_simulation,
	_frame_cost_ai,
	_frame_cost_objects,
	_frame_cost_scripts,
	_frame_cost_effects,
	_frame_cost_interface,
	_frame_cost_audio,
	_frame_cost_visibility,
	_frame_cost_draw_world,
	_frame_cost_draw_objects,
	_frame_cost_draw_effects,
	_frame_cost_draw_interface,
	_frame_cost_draw_other,
	_frame_cost_present,
	_frame_cost_shaders,
	_frame_cost_textures,
	_frame_cost_gpu_wait,
	_frame_cost_storage,
	_frame_cost_checkpoint,
	_frame_cost_throttle,
	NUMBER_OF_FRAME_COSTS
};

enum frame_count
{
	_frame_count_ticks = 0,
	_frame_count_extra_ticks,
	_frame_count_shaders_compiled,
	_frame_count_shaders_linked,
	_frame_count_textures,
	_frame_count_texture_bytes,
	_frame_count_buffers,
	_frame_count_buffer_bytes,
	_frame_count_gpu_waits,
	_frame_count_reads,
	_frame_count_read_bytes,
	_frame_count_writes,
	_frame_count_write_bytes,
	_frame_count_checkpoints,
	_frame_count_draws,
	_frame_count_triangles,
	_frame_count_objects_drawn,
	_frame_count_characters_drawn,
	_frame_count_vehicles_drawn,
	_frame_count_particles,
	_frame_count_effects,
	_frame_count_explosions,
	/* draws of an effect gone without while its program links (d3d8_gl.c) */
	_frame_count_draws_left_out,
	/* copies of a whole render target, each for a draw that samples the
	target it draws into (d3d8_gl.c: feedback_copy) */
	_frame_count_feedback_copies,
	NUMBER_OF_FRAME_COUNTS
};

enum frame_event
{
	_frame_event_respawn_bit = 0,
	_frame_event_vehicle_bit,
	_frame_event_new_area_bit,
	_frame_event_new_bsp_bit,
	_frame_event_menu_bit
};

#ifdef HALO_FRAME_COSTS

/* one of the main loop's timed steps (profile_sections.h), whose name says
its cost (FALSE until looked up; none for a name the table lacks) */
struct frame_cost_section
{
	const char *name;
	signed char known;
	signed char cost;
};

void frame_cost_enter(int cost);
void frame_cost_exit(void);
void frame_cost_section_enter(struct frame_cost_section *section);
void frame_cost_section_exit(struct frame_cost_section *section);
void frame_count_add(int count, unsigned long amount);

/* web_frame_costs.c, for the main loop, the renderer and the page's words */
void frame_costs_begin(void);
void frame_costs_shown(unsigned long frame, double frame_time, double late);
void frame_costs_end(void);
void frame_costs_wrap_gl(void);

/* port/linux/game/frame_scene.c */
void frame_scene_update(int main_menu_loaded);
void frame_scene_objects(const long *object_indices, short count);
void frame_scene_set(unsigned long events, long tick);
void frame_scene_match(const char *map, int again, int mode, int players, int bots, int local_players);

#define frame_cost_scope(cost, statement) { frame_cost_enter(cost); statement frame_cost_exit(); }
#define frame_cost_scope_enter(cost) frame_cost_enter(cost);
#define frame_cost_scope_exit() frame_cost_exit();
#define frame_count(count, amount) frame_count_add(count, (unsigned long)(amount));

#else

#define frame_cost_scope(cost, statement) statement
#define frame_cost_scope_enter(cost)
#define frame_cost_scope_exit()
#define frame_count(count, amount)
#define frame_costs_begin() ((void)0)
#define frame_costs_end() ((void)0)
#define frame_scene_update(main_menu_loaded) ((void)0)
#define frame_scene_objects(object_indices, count) ((void)0)

#endif

#endif
