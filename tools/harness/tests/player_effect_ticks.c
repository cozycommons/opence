/*
PLAYER_EFFECT_TICKS.C (test)

The real screen flash and damage indicator state of player_effects.c
(player_effect_get_screen_flash, player_effect_get_damage_indicators,
player_effect_clear_damage_indicators, player_effect_update_screen_flash,
player_effect_initialize_for_new_map, player_effect_screen_fade_in,
player_effect_screen_fade_out) over a fake 30 Hz clock with several rendered
frames per tick. Each tick's flash level and damage indicator age must hold
across every frame of that tick, a one-tick flash must last the whole tick and
then end, and mid-tick hits, clears, scripted fades, pause, map changes,
saved-game/checkpoint loads (including time going back), and split screen must
all work without stale values. test_player_effect_ticks.py extracts the enums,
structures, globals, and functions from the sources (config.inc, under_test.inc).
*/

#include <math.h>
#include "harness.h"

typedef unsigned short word;

enum
{
	MAXIMUM_LOCAL_PLAYERS = 4,
	MAXIMUM_NUMBER_OF_LOCAL_PLAYERS = 4,
	TICKS_PER_SECOND = 30,
	_error_silent = 0,
	_transition_function_linear = 0,
	_transition_function_cosine = 1,
};

#define VALID_INDEX(index, count) ((index) >= 0 && (index) < (count))
#define PIN(value, low, high) ((value) < (low) ? (low) : ((value) > (high) ? (high) : (value)))
#define SET_FLAG(flags, bit, value) \
	do \
	{ \
		if (value) \
			(flags) |= (byte)FLAG(bit); \
		else \
			(flags) &= (byte)~FLAG(bit); \
	} while (0)
#define csmemset memset
#define csmemcpy memcpy
#define csmemcmp memcmp
#define match_vassert(file, line, condition, message) ((void)0)
#define match_assert_valid_real(file, line, value) ((void)0)
#define error(...) ((void)0)

typedef union real_euler_angles3d
{
	real n[3];
	struct { real yaw, pitch, roll; };
} real_euler_angles3d;

typedef union real_rgb_color
{
	real n[3];
	struct { real red, green, blue; };
} real_rgb_color;

typedef union real_argb_color
{
	real n[4];
	struct
	{
		real alpha;
		union
		{
			real_rgb_color rgb;
			struct { real red, green, blue; };
		};
	};
} real_argb_color;

typedef struct
{
	real scale;
	real_vector3d forward, left, up;
	real_point3d position;
} real_matrix4x3;

#include "config.inc"

static struct player_effect_globals_definition globals_storage;
static long fake_time;
static short fake_elapsed;
static boolean fake_console;

static long game_time_get(void) { return fake_time; }
static short game_time_get_elapsed(void) { return fake_elapsed; }
static boolean console_is_active(void) { return fake_console; }

static real transition_function_evaluate(short function, real value)
{
	if (function == _transition_function_cosine)
		return (1.0f - (real)cos(3.14159265358979323846 * (double)value)) * 0.5f;
	return value;
}

#include "under_test.inc"

static int near_real(real a, real b)
{
	return fabsf(a - b) < 1.0e-4f;
}

static void reset_world(long start_time)
{
	player_effect_globals = &globals_storage;
	fake_time = start_time;
	fake_elapsed = 0;
	fake_console = FALSE;
	player_effect_initialize_for_new_map();
}

static struct screen_flash_definition make_flash(short priority, real duration_ticks, real max_intensity, real red)
{
	struct screen_flash_definition flash;

	memset(&flash, 0, sizeof(flash));
	flash.type = _screen_flash_type_lighten;
	flash.priority = priority;
	flash.duration = duration_ticks / (real)TICKS_PER_SECOND;
	flash.fade_function = _transition_function_linear;
	flash.max_intensity = max_intensity;
	flash.zero_scale_factor = max_intensity;
	flash.screen_flash_color.alpha = 1.0f;
	flash.screen_flash_color.red = red;
	flash.screen_flash_color.green = 0.0f;
	flash.screen_flash_color.blue = 0.0f;
	return flash;
}

static struct render_screen_flash sample_flash(short player)
{
	struct render_screen_flash out;

	memset(&out, 0, sizeof(out));
	player_effect_get_screen_flash(player, &out);
	return out;
}

static void advance_tick(short ticks)
{
	fake_time += ticks;
	fake_elapsed = ticks;
}

static void sub_frame(void)
{
	fake_elapsed = 0;
}

int main(int argc, char **argv)
{
	const char *case_name = argc > 1 ? argv[1] : "";

	/* A four-tick flash drawn at four frames per tick holds each tick's own
	level across all four frames, rather than spiking on frame 0 and dropping
	to the next tick's level on frames 1-3. */
	CASE("flash-multi-frame")
	{
		struct screen_flash_definition def = make_flash(_screen_flash_low_priority, 4.0f, 0.8f, 1.0f);
		int tick, frame;

		reset_world(10);
		player_effect_update_screen_flash(0, player_effect_get(0), &def, 1.0f, 1.0f);
		for (tick = 0; tick < 4; tick++)
		{
			real expected = 0.8f * ((real)(4 - tick) / 4.0f);

			advance_tick(1);
			for (frame = 0; frame < 4; frame++)
			{
				struct render_screen_flash got;

				if (frame > 0)
					sub_frame();
				got = sample_flash(0);
				CHECK(got.type == _render_screen_flash_type_lighten,
					"tick %d frame %d lost flash type (%d)", tick, frame, got.type);
				CHECK(near_real(got.intensity, expected),
					"tick %d frame %d intensity %.4f, expected %.4f", tick, frame, got.intensity, expected);
			}
		}
		advance_tick(1);
		for (frame = 0; frame < 4; frame++)
		{
			struct render_screen_flash got;

			if (frame > 0)
				sub_frame();
			got = sample_flash(0);
			CHECK(got.type == _render_screen_flash_type_none && got.intensity == 0.0f,
				"flash lingered past end on frame %d (%.4f)", frame, got.intensity);
		}
		return 0;
	}

	/* A one-tick flash (and a zero-duration flash) must last every frame of
	its tick and end on the next tick. */
	CASE("flash-one-tick")
	{
		struct screen_flash_definition one = make_flash(_screen_flash_low_priority, 1.0f, 0.6f, 1.0f);
		struct screen_flash_definition zero = make_flash(_screen_flash_low_priority, 0.0f, 0.5f, 0.5f);
		struct render_screen_flash got;
		int frame;

		reset_world(20);
		player_effect_update_screen_flash(0, player_effect_get(0), &one, 1.0f, 1.0f);
		advance_tick(1);
		for (frame = 0; frame < 4; frame++)
		{
			if (frame > 0)
				sub_frame();
			got = sample_flash(0);
			CHECK(got.type == _render_screen_flash_type_lighten && near_real(got.intensity, 0.6f),
				"one-tick flash vanished or dropped on frame %d (type %d, %.4f)", frame, got.type, got.intensity);
		}
		advance_tick(1);
		got = sample_flash(0);
		CHECK(got.type == _render_screen_flash_type_none && got.intensity == 0.0f,
			"one-tick flash did not end on the next tick (%.4f)", got.intensity);

		player_effect_update_screen_flash(0, player_effect_get(0), &zero, 1.0f, 1.0f);
		advance_tick(1);
		for (frame = 0; frame < 4; frame++)
		{
			if (frame > 0)
				sub_frame();
			got = sample_flash(0);
			CHECK(got.type == _render_screen_flash_type_lighten && near_real(got.intensity, 0.5f),
				"zero-duration flash vanished on frame %d (type %d, %.4f)", frame, got.type, got.intensity);
		}
		advance_tick(1);
		got = sample_flash(0);
		CHECK(got.type == _render_screen_flash_type_none && got.intensity == 0.0f,
			"zero-duration flash did not end on the next tick (%.4f)", got.intensity);
		return 0;
	}

	/* A new hit starting between two frames of one tick shows immediately,
	while a lower-priority rejected hit in the same tick does not disturb the
	cached flash; two hits in one tick before its first frame pick the winner
	and hold it for the tick. */
	CASE("flash-mid-tick-and-two-hits")
	{
		struct screen_flash_definition low = make_flash(_screen_flash_low_priority, 4.0f, 0.4f, 0.25f);
		struct screen_flash_definition high = make_flash(_screen_flash_high_priority, 4.0f, 0.9f, 1.0f);
		struct screen_flash_definition mid = make_flash(_screen_flash_medium_priority, 2.0f, 0.5f, 0.5f);
		struct render_screen_flash got;

		reset_world(30);
		/* Frame 0 of tick 31 has no flash. */
		advance_tick(1);
		got = sample_flash(0);
		CHECK(got.type == _render_screen_flash_type_none, "unexpected initial flash");

		/* Hit arrives between frame 0 and frame 1 of tick 31. */
		player_effect_update_screen_flash(0, player_effect_get(0), &low, 1.0f, 1.0f);
		sub_frame();
		got = sample_flash(0);
		CHECK(got.type == _render_screen_flash_type_lighten && near_real(got.intensity, 0.4f),
			"mid-tick hit hidden on frame 1 (%.4f)", got.intensity);
		sub_frame();
		got = sample_flash(0);
		CHECK(near_real(got.intensity, 0.4f), "mid-tick hit changed on frame 2 (%.4f)", got.intensity);

		/* Higher-priority hit arrives between frame 2 and frame 3 of tick 31. */
		player_effect_update_screen_flash(0, player_effect_get(0), &high, 1.0f, 1.0f);
		sub_frame();
		got = sample_flash(0);
		CHECK(near_real(got.intensity, 0.9f) && near_real(got.color.red, 1.0f),
			"second mid-tick hit did not replace first (%.4f)", got.intensity);

		/* Tick 32: frame 0 draws 0.9; a rejected lower-priority hit before frame 1
		must not invalidate tick 32's cached 0.9. */
		advance_tick(1);
		got = sample_flash(0);
		CHECK(near_real(got.intensity, 0.9f), "tick 32 frame 0 expected 0.9, got %.4f", got.intensity);
		player_effect_update_screen_flash(0, player_effect_get(0), &mid, 1.0f, 1.0f);
		sub_frame();
		got = sample_flash(0);
		CHECK(near_real(got.intensity, 0.9f),
			"rejected lower-priority hit disturbed tick 32 frame 1 (%.4f)", got.intensity);

		/* Two hits before tick 33's first frame: low then high -> high wins for all frames. */
		reset_world(40);
		player_effect_update_screen_flash(0, player_effect_get(0), &low, 1.0f, 1.0f);
		player_effect_update_screen_flash(0, player_effect_get(0), &high, 1.0f, 1.0f);
		advance_tick(1);
		got = sample_flash(0);
		CHECK(near_real(got.intensity, 0.9f), "two-hit tick frame 0 got %.4f", got.intensity);
		sub_frame();
		got = sample_flash(0);
		CHECK(near_real(got.intensity, 0.9f), "two-hit tick frame 1 got %.4f", got.intensity);
		return 0;
	}

	/* Damage indicators hold each tick's count across all four frames of that
	tick, including the final visible tick (29 < TICKS_PER_SECOND). */
	CASE("damage-indicators-multi-frame")
	{
		byte indicators[NUMBER_OF_DAMAGE_INDICATORS];
		int tick, frame;

		reset_world(50);
		player_effect_get(0)->damage_indicator_ticks[1] = 1;
		for (tick = 1; tick <= TICKS_PER_SECOND; tick++)
		{
			advance_tick(1);
			for (frame = 0; frame < 4; frame++)
			{
				if (frame > 0)
					sub_frame();
				player_effect_get_damage_indicators(0, indicators);
				CHECK(indicators[1] == (byte)tick,
					"tick %d frame %d indicator=%u, expected %d", tick, frame, (unsigned)indicators[1], tick);
				CHECK(indicators[0] == 0 && indicators[2] == 0 && indicators[3] == 0,
					"unexpected other direction lit at tick %d frame %d", tick, frame);
			}
		}
		return 0;
	}

	/* Mid-tick damage indicator arrival updates only the changed direction
	without advancing the others; clearing mid-tick immediately zeros all four. */
	CASE("damage-indicators-mid-tick-and-clear")
	{
		byte indicators[NUMBER_OF_DAMAGE_INDICATORS];

		reset_world(60);
		player_effect_get(0)->damage_indicator_ticks[0] = 10;
		advance_tick(1);
		player_effect_get_damage_indicators(0, indicators);
		CHECK(indicators[0] == 10 && indicators[2] == 0, "frame 0 got %u/%u", (unsigned)indicators[0], (unsigned)indicators[2]);

		/* New hit in dir 2 between frame 0 and frame 1: dir 0 must stay 10, dir 2 becomes 1. */
		player_effect_get(0)->damage_indicator_ticks[2] = 1;
		sub_frame();
		player_effect_get_damage_indicators(0, indicators);
		CHECK(indicators[0] == 10 && indicators[2] == 1,
			"mid-tick dir 2 hit gave %u/%u, expected 10/1", (unsigned)indicators[0], (unsigned)indicators[2]);

		/* Second hit in dir 0 between frame 1 and frame 2 resets dir 0 to 1. */
		player_effect_get(0)->damage_indicator_ticks[0] = 1;
		sub_frame();
		player_effect_get_damage_indicators(0, indicators);
		CHECK(indicators[0] == 1 && indicators[2] == 1,
			"mid-tick dir 0 refresh gave %u/%u, expected 1/1", (unsigned)indicators[0], (unsigned)indicators[2]);

		/* Clear mid-tick: next frame of the same tick reads all zeros. */
		player_effect_clear_damage_indicators(0);
		sub_frame();
		player_effect_get_damage_indicators(0, indicators);
		CHECK(indicators[0] == 0 && indicators[1] == 0 && indicators[2] == 0 && indicators[3] == 0,
			"clear mid-tick left %u,%u,%u,%u",
			(unsigned)indicators[0], (unsigned)indicators[1], (unsigned)indicators[2], (unsigned)indicators[3]);
		return 0;
	}

	/* Scripted screen fade stays driven by game_time_get() and overrides player flash. */
	CASE("scripted-fade")
	{
		struct screen_flash_definition def = make_flash(_screen_flash_high_priority, 4.0f, 0.9f, 1.0f);
		struct render_screen_flash got;

		reset_world(100);
		player_effect_update_screen_flash(0, player_effect_get(0), &def, 1.0f, 1.0f);
		player_effect_screen_fade_out(0.2f, 0.4f, 0.6f, 10);
		advance_tick(5);
		got = sample_flash(0);
		CHECK(got.type == _render_screen_flash_type_lighten && near_real(got.color.green, 0.4f) &&
			near_real(got.intensity, 0.5f),
			"scripted fade out at halfway gave type %d green %.2f intensity %.4f",
			got.type, got.color.green, got.intensity);
		sub_frame();
		got = sample_flash(0);
		CHECK(near_real(got.intensity, 0.5f), "scripted fade changed on subframe (%.4f)", got.intensity);
		return 0;
	}

	/* Pause freezes game time and elapsed=0: flash and indicators hold steady
	without advancing, then continue normally once unpaused. */
	CASE("pause")
	{
		struct screen_flash_definition def = make_flash(_screen_flash_low_priority, 3.0f, 0.9f, 1.0f);
		struct render_screen_flash got;
		byte indicators[NUMBER_OF_DAMAGE_INDICATORS];
		int frame;

		reset_world(70);
		player_effect_update_screen_flash(0, player_effect_get(0), &def, 1.0f, 1.0f);
		player_effect_get(0)->damage_indicator_ticks[3] = 5;
		advance_tick(1);
		got = sample_flash(0);
		player_effect_get_damage_indicators(0, indicators);
		CHECK(near_real(got.intensity, 0.9f) && indicators[3] == 5, "pre-pause level wrong");

		/* 20 paused frames: game_time unchanged, elapsed=0. */
		for (frame = 0; frame < 20; frame++)
		{
			sub_frame();
			got = sample_flash(0);
			player_effect_get_damage_indicators(0, indicators);
			CHECK(near_real(got.intensity, 0.9f) && indicators[3] == 5,
				"paused frame %d drifted (%.4f, %u)", frame, got.intensity, (unsigned)indicators[3]);
		}

		/* Unpause: next tick advances cleanly to 2/3 and 6. */
		advance_tick(1);
		got = sample_flash(0);
		player_effect_get_damage_indicators(0, indicators);
		CHECK(near_real(got.intensity, 0.6f) && indicators[3] == 6,
			"post-pause tick gave %.4f / %u, expected 0.6 / 6", got.intensity, (unsigned)indicators[3]);
		return 0;
	}

	/* Map change and saved-game/checkpoint load (game time going backwards, or
	restoring different state at the exact same tick) never serve stale cached
	effects. */
	CASE("map-change-and-checkpoint")
	{
		struct screen_flash_definition def = make_flash(_screen_flash_low_priority, 4.0f, 0.8f, 1.0f);
		struct player_effect_globals_definition checkpoint;
		struct player_effect_globals_definition checkpoint_mid;
		struct render_screen_flash got;
		byte indicators[NUMBER_OF_DAMAGE_INDICATORS];

		reset_world(10);
		/* Save a clean checkpoint at tick 10. */
		checkpoint = globals_storage;

		/* Also build a checkpoint at tick 10 with the same flash mid-decay (time_left == 2, !just_started). */
		player_effect_update_screen_flash(0, player_effect_get(0), &def, 1.0f, 1.0f);
		player_effect_get(0)->screen_flash_time_left = 2;
		SET_FLAG(player_effect_get(0)->flags, _player_effect_screen_flash_just_started_bit, FALSE);
		checkpoint_mid = globals_storage;
		globals_storage = checkpoint;

		/* Advance to tick 50 and start a flash + indicator; advance two ticks so
		tick 52 caches intensity 0.6 with time_left_after == 2. */
		advance_tick(40);
		player_effect_update_screen_flash(0, player_effect_get(0), &def, 1.0f, 1.0f);
		player_effect_get(0)->damage_indicator_ticks[0] = 1;
		advance_tick(1);
		got = sample_flash(0);
		player_effect_get_damage_indicators(0, indicators);
		CHECK(near_real(got.intensity, 0.8f) && indicators[0] == 1, "active state before revert wrong");
		advance_tick(1);
		got = sample_flash(0);
		CHECK(near_real(got.intensity, 0.6f), "tick 52 intensity wrong (%.4f)", got.intensity);

		/* Revert to checkpoint_mid at tick 10 (game time goes backwards, while
		time_left and source match tick 52's post-frame state): must show 0.4, not 0.6. */
		globals_storage = checkpoint_mid;
		fake_time = 10;
		fake_elapsed = 0;
		got = sample_flash(0);
		CHECK(near_real(got.intensity, 0.4f),
			"checkpoint revert backwards served stale cached 0.6 instead of 0.4 (%.4f)", got.intensity);

		/* Revert to clean checkpoint at tick 10. */
		globals_storage = checkpoint;
		fake_time = 10;
		fake_elapsed = 0;
		got = sample_flash(0);
		player_effect_get_damage_indicators(0, indicators);
		CHECK(got.type == _render_screen_flash_type_none && indicators[0] == 0,
			"checkpoint revert served stale flash/indicator (type %d, ind %u)", got.type, (unsigned)indicators[0]);

		/* Advance after revert: must keep updating normally, not freeze until tick 53. */
		player_effect_update_screen_flash(0, player_effect_get(0), &def, 1.0f, 1.0f);
		player_effect_get(0)->damage_indicator_ticks[0] = 1;
		advance_tick(1);
		got = sample_flash(0);
		player_effect_get_damage_indicators(0, indicators);
		CHECK(near_real(got.intensity, 0.8f) && indicators[0] == 1, "tick 11 after revert wrong");
		advance_tick(1);
		got = sample_flash(0);
		player_effect_get_damage_indicators(0, indicators);
		CHECK(near_real(got.intensity, 0.6f) && indicators[0] == 2,
			"tick 12 after revert froze (%.4f, %u)", got.intensity, (unsigned)indicators[0]);

		/* Revert to a saved state at the EXACT same tick (12) with no flash/indicators. */
		globals_storage = checkpoint;
		fake_elapsed = 0;
		got = sample_flash(0);
		player_effect_get_damage_indicators(0, indicators);
		CHECK(got.type == _render_screen_flash_type_none && indicators[0] == 0,
			"same-tick checkpoint revert served stale state (type %d, ind %u)", got.type, (unsigned)indicators[0]);

		/* Map change at the same game_time must also drop cached values. */
		player_effect_update_screen_flash(0, player_effect_get(0), &def, 1.0f, 1.0f);
		player_effect_get(0)->damage_indicator_ticks[1] = 3;
		advance_tick(1);
		got = sample_flash(0);
		player_effect_get_damage_indicators(0, indicators);
		CHECK(near_real(got.intensity, 0.8f) && indicators[1] == 3, "pre-map-change state wrong");
		player_effect_initialize_for_new_map();
		sub_frame();
		got = sample_flash(0);
		player_effect_get_damage_indicators(0, indicators);
		CHECK(got.type == _render_screen_flash_type_none && indicators[1] == 0,
			"map change served stale state (type %d, ind %u)", got.type, (unsigned)indicators[1]);
		return 0;
	}

	/* A network co-op host's revert can put back a checkpoint in the tick
	already drawn: its counts are shown, not the ones drawn before it. */
	CASE("same-tick-revert")
	{
		byte indicators[NUMBER_OF_DAMAGE_INDICATORS];

		reset_world(200);
		player_effect_get(0)->damage_indicator_ticks[0] = 29;
		advance_tick(1);
		player_effect_get_damage_indicators(0, indicators);
		CHECK(indicators[0] == 29, "first frame showed %u", (unsigned)indicators[0]);
		player_effect_port_forget_tick();
		player_effect_get(0)->damage_indicator_ticks[0] = 30;
		sub_frame();
		player_effect_get_damage_indicators(0, indicators);
		CHECK(indicators[0] == 30, "the reverted tick showed %u", (unsigned)indicators[0]);
		return 0;
	}

	/* Split screen: each local player keeps independent flash and indicator caches. */
	CASE("split-screen")
	{
		struct screen_flash_definition p0_def = make_flash(_screen_flash_low_priority, 4.0f, 0.8f, 1.0f);
		struct screen_flash_definition p1_def = make_flash(_screen_flash_low_priority, 2.0f, 0.4f, 0.25f);
		struct render_screen_flash f0, f1;
		byte i0[NUMBER_OF_DAMAGE_INDICATORS], i1[NUMBER_OF_DAMAGE_INDICATORS];

		reset_world(80);
		player_effect_update_screen_flash(0, player_effect_get(0), &p0_def, 1.0f, 1.0f);
		player_effect_update_screen_flash(1, player_effect_get(1), &p1_def, 1.0f, 1.0f);
		player_effect_get(0)->damage_indicator_ticks[0] = 2;
		player_effect_get(1)->damage_indicator_ticks[2] = 7;

		advance_tick(1);
		f0 = sample_flash(0);
		f1 = sample_flash(1);
		player_effect_get_damage_indicators(0, i0);
		player_effect_get_damage_indicators(1, i1);
		CHECK(near_real(f0.intensity, 0.8f) && near_real(f1.intensity, 0.4f), "split screen frame 0 flash wrong");
		CHECK(i0[0] == 2 && i1[2] == 7, "split screen frame 0 indicators wrong");

		sub_frame();
		f0 = sample_flash(0);
		f1 = sample_flash(1);
		player_effect_get_damage_indicators(0, i0);
		player_effect_get_damage_indicators(1, i1);
		CHECK(near_real(f0.intensity, 0.8f) && near_real(f1.intensity, 0.4f), "split screen frame 1 flash wrong");
		CHECK(i0[0] == 2 && i1[2] == 7, "split screen frame 1 indicators wrong");

		/* Clearing player 0's indicators must not clear player 1's. */
		player_effect_clear_damage_indicators(0);
		sub_frame();
		player_effect_get_damage_indicators(0, i0);
		player_effect_get_damage_indicators(1, i1);
		CHECK(i0[0] == 0 && i1[2] == 7, "clearing player 0 disturbed player 1 (%u, %u)", (unsigned)i0[0], (unsigned)i1[2]);
		return 0;
	}

	CHECK(FALSE, "unknown case: %s", case_name);
	return 1;
}
