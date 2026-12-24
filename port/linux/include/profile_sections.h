/*
PROFILE_SECTIONS.H

The profiling build's CPU sections around the game's steps (configure.py
--profile, port/linux/src/profile_trace.c): in a normal build each wraps
its statement and leaves nothing else, but for the browser's, which adds up
the frame's time by the same sections (frame_costs.h).
*/

#ifndef __PROFILE_SECTIONS_H
#define __PROFILE_SECTIONS_H

#ifdef HALO_PROFILE

#include "cseries/profile.h"

/* these macros leave no tokens in a normal build: call sites have no trailing
semicolon. a call site may be an unbraced if-branch: in a normal build
profile_scope is the statement alone. */
#define PROFILE_SECTION(variable, name) static struct profile_section variable = { name, NONE, TRUE };
#define profile_scope_enter(variable) profile_enter(variable)
#define profile_scope_exit(variable) profile_exit(variable)
#define profile_scope(variable, statement) { profile_enter(variable) statement profile_exit(variable) }

#elif defined(HALO_WEB)

/* the browser build's frame costs, always on: the page shows why a frame was
slow (frame_costs.h) */
#include "frame_costs.h"

#define PROFILE_SECTION(variable, name) static struct frame_cost_section variable = { name, 0, 0 };
#define profile_scope_enter(variable) frame_cost_section_enter(&variable);
#define profile_scope_exit(variable) frame_cost_section_exit(&variable);
#define profile_scope(variable, statement) { frame_cost_section_enter(&variable); statement frame_cost_section_exit(&variable); }

#else

#define PROFILE_SECTION(variable, name)
#define profile_scope_enter(variable)
#define profile_scope_exit(variable)
#define profile_scope(variable, statement) statement

#endif

#endif
