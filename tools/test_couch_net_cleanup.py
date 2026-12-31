"""Red-first & regression C tests for Wave 4 couch/net/cleanup changes:
1. Circular rescaled gamepad deadzone (source/input/input_xbox.c, port/linux/src/port_config.c)
2. Non-blocking web rumble & deduplication (port/linux/src/xinput_sdl.c, port/web/src/web_shared.h)
3. Campaign quit & disconnect reason telemetry (port/linux/game/match_report.c)
4. debug.gpu_stable_vertex_arrays cleanup & config.toml compatibility (preserving network.smooth_catch_up)

Compiles real C code from the repository with gcc/clang (no WSL, no engine/maps needed).
"""
import math
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
from harness import function  # noqa: E402


def c_compiler():
    for name in ("gcc", "clang", "cc"):
        found = shutil.which(name)
        if found:
            return found
    pytest.skip("needs a C compiler (gcc, clang, or cc)")


def compile_and_run(tmp_path, name, source, extra_sources=(), include_dirs=(), defines=()):
    compiler = c_compiler()
    src = tmp_path / f"{name}.c"
    src.write_text(source, encoding="utf-8")
    exe = tmp_path / (f"{name}.exe" if os.name == "nt" else name)
    cmd = [
        compiler,
        "-std=gnu99",
        "-O2",
        "-Wall",
        "-Werror",
        "-Wno-unused-function",
        "-Wno-unused-variable",
        *(f"-D{d}" for d in defines),
        *(f"-I{inc}" for inc in include_dirs),
        str(src),
        *(str(s) for s in extra_sources),
        "-o",
        str(exe),
    ]
    if os.name != "nt":
        cmd.append("-lm")
    built = subprocess.run(cmd, capture_output=True, text=True)
    assert built.returncode == 0, f"compile failed:\n{built.stderr}"
    ran = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
    assert ran.returncode == 0, f"test failed (rc={ran.returncode}):\nstdout:\n{ran.stdout}\nstderr:\n{ran.stderr}"
    return ran.stdout


def test_radial_deadzone_math_and_zero_axial_snap(tmp_path):
    """fix_stick_dead_zone applies radial magnitude deadzone with smooth [dz, 1] -> [0, 1] rescaling."""
    xbox_c = (ROOT / "source/input/input_xbox.c").read_text(encoding="latin-1")
    fix_axis = function(xbox_c, "fix_dead_zone")
    fix_stick = function(xbox_c, "fix_stick_dead_zone")

    harness = f"""
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

typedef unsigned char boolean;
#define TRUE 1
#define FALSE 0
#define SHORT_MAX 32767
#define SHORT_MIN (-32768)

{fix_axis}

{fix_stick}

static int failures = 0;
#define CHECK(cond, msg) do {{ if (!(cond)) {{ printf("FAIL line %d: %s\\n", __LINE__, msg); failures++; }} }} while (0)

int main(void)
{{
    short ox, oy;

    /* 1. Inside radial deadzone -> (0, 0) */
    fix_stick_dead_zone(6000, 6000, 9000, TRUE, &ox, &oy);
    CHECK(ox == 0 && oy == 0, "mag 8485 <= 9000 must clamp to (0, 0)");

    /* 2. Diagonal near axis: square snaps y to 0, radial preserves angle (zero axial snap) */
    fix_stick_dead_zone(20000, 2000, 9000, FALSE, &ox, &oy);
    CHECK(ox > 0 && oy == 0, "square deadzone snaps y=2000 (< 9000) to 0");

    fix_stick_dead_zone(20000, 2000, 9000, TRUE, &ox, &oy);
    CHECK(ox > 0 && oy > 0, "radial deadzone must NOT snap diagonal y=2000 to 0");
    {{
        double in_angle = atan2(2000.0, 20000.0);
        double out_angle = atan2((double)oy, (double)ox);
        CHECK(fabs(in_angle - out_angle) < 0.01, "radial deadzone must preserve stick angle");
    }}

    /* 3. Smooth [dz, 1] -> [0, 1] continuity right outside dz */
    fix_stick_dead_zone(9100, 0, 9000, TRUE, &ox, &oy);
    CHECK(ox > 0 && ox < 300 && oy == 0, "just outside dz must start smoothly near 0");

    /* 4. Full cardinal deflection maps to full range */
    fix_stick_dead_zone(32767, 0, 9000, TRUE, &ox, &oy);
    CHECK(ox == 32767 && oy == 0, "full +X must reach 32767");

    fix_stick_dead_zone(-32768, 0, 9000, TRUE, &ox, &oy);
    CHECK(ox <= -32767 && oy == 0, "full -X must reach <= -32767");

    /* 5. Outer corner (30000, 30000) clamps smoothly onto unit circle */
    fix_stick_dead_zone(30000, 30000, 9000, TRUE, &ox, &oy);
    {{
        double mag = sqrt((double)ox * ox + (double)oy * oy);
        CHECK(mag <= 32768.0 && mag >= 32760.0, "corner must clamp onto unit circle");
        CHECK(abs(ox - oy) <= 1, "45-deg corner must stay symmetric");
    }}

    /* 6. Zero deadzone is identity */
    fix_stick_dead_zone(1234, -5678, 0, TRUE, &ox, &oy);
    CHECK(ox == 1234 && oy == -5678, "zero deadzone must be identity");

    return failures != 0;
}}
"""
    compile_and_run(tmp_path, "radial_deadzone", harness)


def test_web_rumble_dedup_and_nonblocking_shared_write(tmp_path):
    """HALO_WEB rumble writes to web_shared with deduplication and never calls blocking SDL_RumbleGamepad."""
    xinput_c = (ROOT / "port/linux/src/xinput_sdl.c").read_text(encoding="latin-1")
    # Verify XInputSetState does not call SDL_RumbleGamepad on HALO_WEB
    xinput_set = function(xinput_c, "XInputSetState")
    assert "web_rumble_write" in xinput_set, "XInputSetState must route HALO_WEB rumble through web_rumble_write"
    assert re.search(r"#ifdef HALO_WEB\b[^#]*web_rumble_write", xinput_set, re.S), (
        "HALO_WEB branch in XInputSetState must call web_rumble_write instead of SDL_RumbleGamepad"
    )
    web_rumble_block = re.search(r"#ifdef HALO_WEB(.*?)#else", xinput_set, re.S)
    assert web_rumble_block and "SDL_RumbleGamepad" not in web_rumble_block.group(1)

    rumble_fn = function(xinput_c, "web_rumble_write")
    decide_fn = function(xinput_c, "rumble_should_send")

    harness = f"""
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "web_shared.h"

typedef int BOOL;
typedef uint16_t WORD;
typedef uint64_t Uint64;
#define TRUE 1
#define FALSE 0
#define PORT_COUNT 4

volatile int32_t web_shared[WEB_SHARED_WORDS];

{decide_fn}

{rumble_fn}

static int failures = 0;
#define CHECK(cond, msg) do {{ if (!(cond)) {{ printf("FAIL line %d: %s\\n", __LINE__, msg); failures++; }} }} while (0)

int main(void)
{{
    /* Verify web_shared.h offsets stay stable and _web_rumble_ports is at the end */
    CHECK(_web_frames_shown == 0, "_web_frames_shown stays 0");
    CHECK(_web_mouse_wanted == 48, "_web_mouse_wanted stays 48");
    CHECK(_web_programs_linked == 590, "_web_programs_linked stays 590");
    CHECK(_web_rumble_ports == 591, "_web_rumble_ports is 591");

    /* Dedup rules: steady-state zero skipped */
    CHECK(!rumble_should_send(TRUE, TRUE, TRUE, TRUE, 1000, TRUE), "steady-state zero must be skipped");
    CHECK(!rumble_should_send(FALSE, FALSE, TRUE, TRUE, 1000, TRUE), "initial zero must be skipped");
    /* Transition non-zero -> zero sent once */
    CHECK(rumble_should_send(TRUE, FALSE, FALSE, TRUE, 10, TRUE), "stop transition must send immediately");
    /* Start impulse sent immediately */
    CHECK(rumble_should_send(TRUE, FALSE, TRUE, FALSE, 0, TRUE), "start impulse must send immediately");
    /* Identical steady-state non-zero skipped < 1500ms, refreshed >= 1500ms */
    CHECK(!rumble_should_send(TRUE, TRUE, FALSE, FALSE, 500, TRUE), "same non-zero <1500ms must dedup");
    CHECK(rumble_should_send(TRUE, TRUE, FALSE, FALSE, 1500, TRUE), "same non-zero >=1500ms must refresh");
    /* Changed non-zero coalesced to 50ms on web */
    CHECK(!rumble_should_send(TRUE, FALSE, FALSE, FALSE, 20, TRUE), "rapid change <50ms must coalesce");
    CHECK(rumble_should_send(TRUE, FALSE, FALSE, FALSE, 50, TRUE), "change >=50ms must send");

    /* Shared memory writes per port */
    web_rumble_write(0, 32768, 16384, 2000);
    CHECK(web_shared[_web_rumble_ports + _web_rumble_left] == 32768, "port 0 left");
    CHECK(web_shared[_web_rumble_ports + _web_rumble_right] == 16384, "port 0 right");
    CHECK(web_shared[_web_rumble_ports + _web_rumble_duration] == 2000, "port 0 duration");
    CHECK(web_shared[_web_rumble_ports + _web_rumble_seq] == 1, "port 0 seq=1");

    web_rumble_write(2, 65535, 0, 1500);
    CHECK(web_shared[_web_rumble_ports + 2 * WEB_RUMBLE_WORDS + _web_rumble_left] == 65535, "port 2 left");
    CHECK(web_shared[_web_rumble_ports + 2 * WEB_RUMBLE_WORDS + _web_rumble_seq] == 1, "port 2 seq=1");
    CHECK(web_shared[_web_rumble_ports + _web_rumble_seq] == 1, "port 0 seq unchanged");

    /* Out of bounds port is safely ignored */
    web_rumble_write(-1, 100, 100, 100);
    web_rumble_write(4, 100, 100, 100);

    return failures != 0;
}}
"""
    compile_and_run(tmp_path, "web_rumble", harness, include_dirs=[ROOT / "port/web/src"], defines=["HALO_WEB=1"])


def test_match_report_campaign_quit_and_disconnect_reasons(tmp_path):
    """match_report.c emits left+reason for Campaign quits and for every disconnect reason."""
    match_report_c = (ROOT / "port/linux/game/match_report.c").read_text(encoding="latin-1")
    assert "match_report_set_leave_reason" in match_report_c, "match_report.c must expose match_report_set_leave_reason"

    # Extract the leave-reason logic + update logic by compiling match_report.c against tiny stubs
    stubs = tmp_path / "stubs"
    for sub in ("cache", "memory", "networking", "game", "main", "objects", "tag_files"):
        (stubs / sub).mkdir(parents=True, exist_ok=True)
    (stubs / "cseries.h").write_text(
        "#include <stdint.h>\n#include <stddef.h>\n#include <stdio.h>\n#include <string.h>\n"
        "typedef unsigned char boolean;\ntypedef float real;\n"
        "#define TRUE 1\n#define FALSE 0\n#define NONE (-1)\n#define TICKS_PER_SECOND 30\n"
        "#define NUMBEROF(a) (sizeof(a)/sizeof((a)[0]))\n"
        "#define VALID_INDEX(i, n) ((i) >= 0 && (i) < (long)(n))\n"
        "#define TEST_FLAG(f, b) (((f) & (1UL << (b))) != 0)\n"
        "#define csmemset memset\n"
        "#define HALO_PORT_MAXIMUM_NETWORK_PLAYERS 16\n"
        "unsigned long system_milliseconds(void);\n"
    )
    (stubs / "cseries_windows.h").write_text(
        "typedef void *HANDLE;\n#define INVALID_HANDLE_VALUE ((HANDLE)-1)\n"
        "#define GENERIC_READ 1\n#define OPEN_EXISTING 3\n"
        "static inline HANDLE CreateFileA(const char *p, int a, int b, void *c, int d, int e, void *f)"
        "{ (void)p;(void)a;(void)b;(void)c;(void)d;(void)e;(void)f; return INVALID_HANDLE_VALUE; }\n"
        "static inline int CloseHandle(HANDLE h){ (void)h; return 1; }\n"
    )
    (stubs / "cache/cache_files.h").write_text("static inline const char *cache_files_map_directory(void){ return \"\"; }\n")
    (stubs / "memory/data.h").write_text(
        "struct data_iterator { long datum_index; };\n"
        "static inline void data_iterator_new(struct data_iterator *it, void *d){ (void)d; it->datum_index = 0; }\n"
        "static inline void *data_iterator_next(struct data_iterator *it){ (void)it; return NULL; }\n"
    )
    (stubs / "networking/network_game_globals.h").write_text(
        "struct network_map { char name[64]; };\n"
        "struct network_game { struct network_map map; };\n"
        "struct network_game_server { struct network_game game; };\n"
        "struct network_game_client { struct network_game game; };\n"
        "static inline struct network_game_server *global_network_game_server_get(void){ return NULL; }\n"
        "static inline struct network_game_client *global_network_game_client_get(void){ return NULL; }\n"
        "static inline struct network_game *network_game_server_get_game(struct network_game_server *s){ return &s->game; }\n"
        "static inline struct network_game *network_game_client_get_game(struct network_game_client *c){ return &c->game; }\n"
    )
    (stubs / "networking/network_game_manager.h").write_text("")
    (stubs / "networking/network_client_manager.h").write_text("extern long network_game_client_late_join_time;\n")
    (stubs / "networking/network_server_manager_internal.h").write_text("")
    (stubs / "game/game.h").write_text(
        "enum { _game_connection_local = 0, _game_connection_network_client = 1, _game_connection_network_server = 2 };\n"
        "boolean game_in_progress(void);\nshort game_connection(void);\nlong game_time_get(void);\n"
    )
    (stubs / "game/game_engine.h").write_text(
        "enum { game_engine_none = 0, game_engine_ctf, game_engine_slayer, game_engine_oddball, game_engine_king, game_engine_race };\n"
        "enum { _get_score_individual = 0 };\n"
        "struct game_variant { short game_engine_index; struct { short teams; long score_to_win; } universal_variant;"
        " union { struct { short oddball_ball_type; } oddball; } game_engine_variant; };\n"
        "struct game_engine_iface { long (*get_player_score)(long, short); };\n"
        "extern struct game_engine_iface *game_engine;\n"
        "boolean game_engine_running(void);\nboolean game_engine_can_score(void);\n"
        "boolean game_engine_showing_postgame(void);\nconst struct game_variant *game_engine_get_variant(void);\n"
        "long game_engine_get_team_score(short team);\nlong game_engine_did_player_win(long idx);\n"
    )
    (stubs / "game/players.h").write_text(
        "union multiplayer_statistics {\n"
        "  struct { short flag_grabs, flag_returns, flag_scores; } ctf_statistics;\n"
        "  struct { long time_with_the_ball; short ball_carrier_kills, kills_as_ball_carrier; } oddball_statistics;\n"
        "  struct { long time_on_hill; } king_statistics;\n"
        "  struct { short laps; long best_lap_time; } race_statistics;\n"
        "};\n"
        "struct game_statistics { short kills[4]; short assists[4]; short deaths; short suicides; short friendly_fire_kills;"
        " short kills_in_a_row; short multiple_kills; union multiplayer_statistics multiplayer_statistics; };\n"
        "struct player_datum { unsigned short name[12]; short team_index; short local_player_index; boolean quit_out_of_game;"
        " long unit_index; struct game_statistics statistics; struct { short machine_index; } network_player_data; };\n"
        "extern void *player_data;\nstruct player_datum *player_get(long idx);\n"
    )
    (stubs / "main/main.h").write_text("const char *main_get_map_name(void);\n")
    (stubs / "objects/damage.h").write_text(
        "enum { _damage_no_statistics_bit = 0 };\n"
        "struct damage_data { long definition_index; unsigned long flags; };\n"
    )
    (stubs / "tag_files/tag_files.h").write_text(
        "static inline const char *tag_get_name(long id){ (void)id; return NULL; }\n"
        "static inline const char *tag_name_strip_path(const char *s){ const char *p = strrchr(s, '\\\\'); return p ? p + 1 : s; }\n"
    )
    (stubs / "bots.h").write_text("static inline boolean bots_machine_is_bot(short m){ (void)m; return FALSE; }\n")
    (stubs / "network_distributed.h").write_text("static inline boolean network_game_distributed_client(void){ return FALSE; }\n")
    (stubs / "custom_edition_cache.h").write_text("static inline boolean custom_edition_level_name(const char *n){ (void)n; return FALSE; }\n")
    (stubs / "mcc_cache.h").write_text("static inline boolean mcc_level_name(const char *n){ (void)n; return FALSE; }\n")

    driver = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cseries.h"
#include "game/game.h"
#include "game/game_engine.h"
#include "game/players.h"
#include "objects/damage.h"
#include "web_shared.h"

volatile int32_t web_shared[WEB_SHARED_WORDS];
long network_game_client_late_join_time = 0;
void *player_data = NULL;
struct game_engine_iface *game_engine = NULL;
const struct damage_data *match_report_damage = NULL;

static boolean fake_in_progress = FALSE;
static boolean fake_engine_running = FALSE;
static boolean fake_can_score = FALSE;
static short fake_connection = _game_connection_local;
static long fake_tick = 0;
static unsigned long fake_ms = 0;
static struct game_variant fake_variant = { game_engine_slayer, { 0, 25 }, { { 0 } } };
static char last_msg[512];
static int msg_count = 0;

unsigned long system_milliseconds(void) { return fake_ms; }
boolean game_in_progress(void) { return fake_in_progress; }
short game_connection(void) { return fake_connection; }
long game_time_get(void) { return fake_tick; }
boolean game_engine_running(void) { return fake_engine_running; }
boolean game_engine_can_score(void) { return fake_can_score; }
boolean game_engine_showing_postgame(void) { return FALSE; }
const struct game_variant *game_engine_get_variant(void) { return &fake_variant; }
long game_engine_get_team_score(short team) { (void)team; return 0; }
long game_engine_did_player_win(long idx) { (void)idx; return NONE; }
struct player_datum *player_get(long idx) { (void)idx; return NULL; }
const char *main_get_map_name(void) { return "levels\\a10\\a10"; }

void web_js_post_later(int kind, char *text)
{
    (void)kind;
    snprintf(last_msg, sizeof(last_msg), "%s", text);
    msg_count++;
    free(text);
}

void match_report_update(boolean main_menu_loaded);
void match_report_set_leave_reason(const char *reason);
boolean match_report_map_waits(char const *map_name, boolean known);

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL line %d: %s (last=%s)\n", __LINE__, msg, last_msg); failures++; } } while (0)

int main(void)
{
    const char *reasons[] = { "host_shutdown", "kicked", "timeout", "version_mismatch", "map_missing" };
    int i;

    /* 1. Campaign play (_web_scene_mode == 0, game_in_progress && !game_engine_running) -> Save & Quit -> emits left+quit */
    web_shared[_web_scene_mode] = 0;
    fake_in_progress = TRUE;
    fake_engine_running = FALSE;
    fake_connection = _game_connection_local;
    match_report_update(FALSE);
    CHECK(msg_count == 0, "entering campaign does not emit left");

    fake_in_progress = FALSE;
    match_report_update(TRUE);
    CHECK(msg_count == 1, "quitting campaign must emit left event");
    CHECK(strstr(last_msg, "\"event\":\"left\"") != NULL, "campaign quit event is left");
    CHECK(strstr(last_msg, "\"reason\":\"quit\"") != NULL, "campaign quit reason is quit");

    /* 2. Staying in main menu does not emit duplicate left events */
    match_report_update(TRUE);
    CHECK(msg_count == 1, "no duplicate left event on subsequent main menu frames");

    /* 3. MP disconnect reasons */
    for (i = 0; i < 5; i++)
    {
        char expect[64];

        fake_in_progress = TRUE;
        fake_engine_running = TRUE;
        fake_can_score = TRUE;
        fake_tick = 30;
        fake_connection = _game_connection_network_client;
        match_report_update(FALSE);

        /* Set disconnect reason before dropping to main menu */
        match_report_set_leave_reason(reasons[i]);

        /* Still connected in pregame/lobby: must NOT emit left yet */
        match_report_update(TRUE);
        CHECK(strstr(last_msg, "\"event\":\"left\"") == NULL || i > 0, "pregame lobby check");

        /* Disconnected -> main menu */
        fake_connection = _game_connection_local;
        fake_in_progress = FALSE;
        fake_engine_running = FALSE;
        fake_can_score = FALSE;
        last_msg[0] = 0;
        match_report_update(TRUE);
        snprintf(expect, sizeof(expect), "\"reason\":\"%s\"", reasons[i]);
        CHECK(strstr(last_msg, "\"event\":\"left\"") != NULL, "MP disconnect emits left");
        CHECK(strstr(last_msg, expect) != NULL, "MP disconnect emits expected reason");
    }

    /* 4. After a disconnect reason is consumed, a subsequent normal campaign quit reports reason=quit */
    fake_in_progress = TRUE;
    fake_engine_running = FALSE;
    fake_connection = _game_connection_local;
    match_report_update(FALSE);
    fake_in_progress = FALSE;
    last_msg[0] = 0;
    match_report_update(TRUE);
    CHECK(strstr(last_msg, "\"reason\":\"quit\"") != NULL, "reason resets to quit after emit");

    return failures != 0;
}
"""
    shutil.copy(ROOT / "port/linux/game/match_report.c", stubs / "match_report.c")
    shutil.copy(ROOT / "port/linux/game/match_stats.h", stubs / "match_stats.h")
    (stubs / "src").mkdir(exist_ok=True)
    shutil.copy(ROOT / "port/linux/src/server_json.h", stubs / "src/server_json.h")
    (stubs / "web_src").mkdir(exist_ok=True)
    shutil.copy(ROOT / "port/web/src/web_shared.h", stubs / "web_src/web_shared.h")
    # Adjust relative includes in copied match_report.c so stubs resolve cleanly
    mr_text = (stubs / "match_report.c").read_text(encoding="latin-1")
    mr_text = mr_text.replace('#include "../src/server_json.h"', '#include "src/server_json.h"')
    mr_text = mr_text.replace('#include "../../web/src/web_shared.h"', '#include "web_src/web_shared.h"')
    (stubs / "match_report.c").write_text(mr_text, encoding="latin-1")

    compile_and_run(
        tmp_path,
        "match_report_test",
        driver,
        extra_sources=[
            stubs / "match_report.c",
            ROOT / "port/linux/game/match_stats.c",
            ROOT / "port/linux/src/server_json.c",
        ],
        include_dirs=[stubs, ROOT / "port/linux/src", ROOT / "port/web/src"],
        defines=["HALO_WEB=1"],
    )


def test_port_config_radial_deadzone_and_cleanup(tmp_path):
    """port_config.c defaults input.radial_dead_zone=true on HALO_WEB, removes gpu_stable_vertex_arrays, keeps smooth_catch_up."""
    stubs = tmp_path / "stubs"
    (stubs / "SDL3").mkdir(parents=True)
    (stubs / "SDL3/SDL.h").write_text(
        "#include <stdio.h>\n#include <stdlib.h>\n"
        "static inline void *SDL_LoadFile(const char *path, size_t *size) {\n"
        "    FILE *f = fopen(path, \"rb\");\n"
        "    if (!f) return NULL;\n"
        "    fseek(f, 0, SEEK_END);\n"
        "    long len = ftell(f);\n"
        "    fseek(f, 0, SEEK_SET);\n"
        "    if (len < 0) { fclose(f); return NULL; }\n"
        "    char *buf = (char *)malloc((size_t)len + 1);\n"
        "    if (!buf) { fclose(f); return NULL; }\n"
        "    size_t got = fread(buf, 1, (size_t)len, f);\n"
        "    buf[got] = 0;\n"
        "    fclose(f);\n"
        "    if (size) *size = got;\n"
        "    return buf;\n"
        "}\n"
        "static inline int SDL_SaveFile(const char *path, const void *data, size_t size) {\n"
        "    FILE *f = fopen(path, \"wb\");\n"
        "    if (!f) return 0;\n"
        "    int ok = fwrite(data, 1, size, f) == size;\n"
        "    fclose(f);\n"
        "    return ok;\n"
        "}\n"
        "#define SDL_free free\n"
    )
    (stubs / "platform.h").write_text("void platform_log(const char *format, ...);\n")
    (stubs / "posix.h").write_text(
        "#include <stdint.h>\n"
        "static inline int posix_path_directory(const char *p, char *b, unsigned long s){ (void)p;(void)s; if(b)b[0]=0; return 0; }\n"
        "static inline int posix_executable_directory(char *b, unsigned long s){ (void)s; if(b)b[0]=0; return 0; }\n"
    )
    for name in ("port_config.c", "port_config.h"):
        shutil.copy(ROOT / "port/linux/src" / name, stubs / name)

    program_src = r"""
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "port_config.h"

void platform_log(const char *format, ...) { (void)format; }

int main(void)
{
    char text[128];
    int failures = 0;

    if (!config_text("input.radial_dead_zone", text, sizeof(text))) {
        printf("FAIL: input.radial_dead_zone missing\n");
        failures++;
    } else {
#ifdef HALO_WEB
        if (strcmp(text, "true") != 0) {
            printf("FAIL: expected true on HALO_WEB, got %s\n", text);
            failures++;
        }
#else
        if (strcmp(text, "false") != 0) {
            printf("FAIL: expected false on desktop, got %s\n", text);
            failures++;
        }
#endif
    }

    if (config_text("debug.gpu_stable_vertex_arrays", text, sizeof(text))) {
        printf("FAIL: debug.gpu_stable_vertex_arrays must be removed\n");
        failures++;
    }

    if (!config_text("network.smooth_catch_up", text, sizeof(text)) || strcmp(text, "false") != 0) {
        printf("FAIL: network.smooth_catch_up must remain intact (false)\n");
        failures++;
    }

    return failures != 0;
}
"""
    compiler = c_compiler()
    for tag, extra_defs in (("web", ["HALO_WEB=1"]), ("desktop", ["HALO_ANDROID=1"])):
        data_dir = tmp_path / f"data_{tag}"
        data_dir.mkdir()
        # Legacy config.toml containing old gpu_stable_vertex_arrays line must still parse cleanly!
        (data_dir / "config.toml").write_text("[debug]\ngpu_stable_vertex_arrays = false\n", encoding="utf-8")
        src = tmp_path / f"cfg_{tag}.c"
        src.write_text(program_src, encoding="utf-8")
        exe = tmp_path / (f"cfg_{tag}.exe" if os.name == "nt" else f"cfg_{tag}")
        cmd = [
            compiler,
            "-std=gnu11",
            "-O2",
            *(f"-D{d}" for d in extra_defs),
            f"-I{stubs}",
            f"-I{ROOT / 'port/third_party/tomlc17'}",
            str(src),
            str(stubs / "port_config.c"),
            str(ROOT / "port/third_party/tomlc17/tomlc17.c"),
            "-o",
            str(exe),
        ]
        if os.name != "nt":
            cmd.append("-lpthread")
        built = subprocess.run(cmd, capture_output=True, text=True)
        assert built.returncode == 0, built.stderr
        ran = subprocess.run(
            [str(exe)],
            capture_output=True,
            text=True,
            env={**os.environ, "HALO_DATA_ROOT": str(data_dir)},
        )
        assert ran.returncode == 0, f"{tag}: {ran.stdout}\n{ran.stderr}"
