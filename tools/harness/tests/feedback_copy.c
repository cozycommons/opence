/* The web build's copy of a render target for a draw that samples the target it draws into (d3d8_gl.c: feedback_copy):
each copy made is counted in the frame's record, and a draw that finds the copy current makes and counts none. */
#include "harness.h"

#define HALO_GLES
#define HALO_WEB

typedef unsigned int GLuint;
typedef unsigned int GLenum;
typedef int GLint;
typedef int GLsizei;
typedef int BOOL;

#define GL_TEXTURE_2D 1
#define GL_RGBA8 2
#define GL_RGBA 3
#define GL_UNSIGNED_BYTE 4
#define GL_TEXTURE_MAX_LEVEL 5

#include "counts.inc"

struct xgpu_render_target
{
	BOOL depth;
	GLuint texture;
	unsigned long gl_width, gl_height;
	unsigned long written;
};

static unsigned long frame_counts[NUMBER_OF_FRAME_COUNTS];
static unsigned long blits, textures_made, storage_made;
static GLuint blit_source, blit_destination;

#define frame_count(count, amount) frame_counts[count] += (unsigned long)(amount);

static void glGenTextures(GLsizei count, GLuint *names)
{
	CHECK(count == 1, "one texture");
	*names = 100 + (GLuint)++textures_made;
}

static void glBindTexture(GLenum target, GLuint texture)
{
	(void)target, (void)texture;
}

static void glTexImage2D(GLenum target, GLint level, GLint format, GLsizei width, GLsizei height, GLint border,
	GLenum pixel_format, GLenum type, const void *pixels)
{
	(void)target, (void)level, (void)format, (void)width, (void)height, (void)border, (void)pixel_format, (void)type;
	(void)pixels;
	storage_made++;
}

static void glTexParameteri(GLenum target, GLenum name, GLint value)
{
	(void)target, (void)name, (void)value;
}

static void xgpu_gl_state_invalidate(void)
{
}

static void copy_level_by_blit(GLuint source, GLuint destination, GLint level, GLsizei width, GLsizei height)
{
	(void)level, (void)width, (void)height;
	blit_source = source;
	blit_destination = destination;
	blits++;
}

#include "under_test.inc"

int main(int argc, char **argv)
{
	const char *case_name = argc == 2 ? argv[1] : "";
	struct xgpu_render_target target = { FALSE, 7, 640, 480, 1 }, depth = { TRUE, 9, 640, 480, 1 };
	unsigned long draw;
	GLuint copy;

	CASE("counted")
	{
		/* a draw into the target between two that sample it: a copy each, counted each */
		for (draw = 0; draw < 5; draw++)
		{
			target.written++;
			copy = feedback_copy(&target);
			CHECK(copy != target.texture && blit_source == target.texture && blit_destination == copy,
				"the draw samples a copy of the target");
		}
		CHECK(blits == 5 && frame_counts[_frame_count_feedback_copies] == blits, "%lu copies made, %lu counted", blits,
			frame_counts[_frame_count_feedback_copies]);
		/* nothing drawn into it since: the same copy, and none counted */
		for (draw = 0; draw < 3; draw++)
			CHECK(feedback_copy(&target) == copy, "the copy made last");
		CHECK(blits == 5 && frame_counts[_frame_count_feedback_copies] == 5, "%lu copies made, %lu counted", blits,
			frame_counts[_frame_count_feedback_copies]);
		CHECK(textures_made == 1 && storage_made == 1, "one texture holds the copies");
		/* a depth target is sampled as it is */
		CHECK(feedback_copy(&depth) == depth.texture && blits == 5 && frame_counts[_frame_count_feedback_copies] == 5,
			"no copy of a depth target");
		return 0;
	}
	CHECK(0, "unknown case %s", case_name);
	return 1;
}
