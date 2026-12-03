/*
  ==============================
  +mdd_jumpshoot_overbounce

  One jump + shot per key press whose landing is an overbounce on the floor under the crosshair. The view the
  player has is only used to say which floor is meant: the aim of the shot is worked out, the view is turned
  there, the jump and the shot are sent, and the view is turned back.

  Two steps:
    aim     If the floor meant is the one the player stands on, the shot goes as straight down as the engine
            lets a view look - that is the highest jump there is. For a floor at another height a coarse scan
            over the pitch finds the shot that lands on it hardest, first with the yaw left alone (a player
            who is already moving toward it needs no push), then looking away from it, so that the blast
            pushes toward it.
    search  From that aim: every jump-to-shot delay, the pitch up to mdd_jumpshoot_overbounce_nudge degrees
            around it and - when the player stands still - the yaw around it, in steps that move the impact
            by about one unit. Each combination is one knockback and so one landing, and only about one
            landing in twenty ends within the 0.25 unit ground trace; the first ring of the search that
            contains an overbounce on the floor meant supplies the jump, the hardest landing in it.

  Every candidate is simulated the way the server will run it (VQ3, 8 ms usercmds):
    jump usercmd    PM_CheckJump (270 ups) + PM_AirMove, gravity half step, velocity snapped every pmove
    fire usercmd    muzzle from the truncated origin + viewheight + 14 forward, truncated; the missile's speed,
                    splash damage and radius are those of the weapon held (rocket, plasma, BFG), 50 ms prestep
    server frames   the missile advances one server frame at a time; the impact is SnapVectorTowards'ed
    explosion       G_RadiusDamage against the truncated origin's box grown by 1; (int)points;
                    velocity += normalize(exact origin - blast + (0 0 24)) * 5 * points
    flight          free fall against the real map until a move ends within the ground trace untouched
                    (overbounce) or hits the floor (normal landing)

  What can't be known from the client is how many of our usercmds the server has run when the missile
  explodes. Offline that is fixed; mdd_jumpshoot_overbounce_explode_offset shifts it, and the debug cvar
  prints predicted against actual state so it can be calibrated.
  ==============================
*/
#include "cg_rjob.h"

#include "bg_local.h"
#include "bg_pmove.h"
#include "bg_public.h"
#include "cg_cvar.h"
#include "cg_input.h"
#include "cg_local.h"
#include "cg_utils.h"
#include "g_local.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define RJ_PRESTEP_MSEC    50   // MISSILE_PRESTEP_TIME: a missile is stamped level.time - 50 when fired
#define RJ_CMD_MSEC        8    // usercmd / pmove length everything is simulated with
#define RJ_MAX_DELAY       12   // hard cap for mdd_rocketjump_overbounce_delay_max
#define RJ_MAX_PRE         64   // usercmds simulated before the explosion (delay + missile flight)
#define RJ_MAX_POST        1500 // usercmds after the explosion kept to compare the whole flight with the server
#define RJ_MAX_FLIGHT      2500 // usercmds of flight simulated before giving up (20 s)
#define RJ_MAX_MISSILE     60   // server frames a missile is followed
#define RJ_NUDGE_STEP      9    // smallest search step in usercmd angle units (65536 per turn): ~0.05 degrees
#define RJ_YAW_STEPS       12   // yaw steps to either side of the aim that are searched
#define RJ_RESTORE_LAG     5    // usercmds after the blast by which the view is back where the player had it
#define RJ_AIM_MARGIN      .3f  // degrees the straight-down aim stays clear of the pitch clamp
#define RJ_COARSE_STEP     4.f  // degrees between the pitches of the coarse scan
#define RJ_COARSE_MIN      25.f // shallowest pitch of the coarse scan
#define RJ_TARGET_TOL      .5f  // how far from the floor meant a landing may be and still count as on it
#define RJ_OB_MIN_SPEED    100  // downward speed still held on the ground that counts as an overbounce
#define RJ_PITCH_LIMIT     (16000.f * 360.f / 65536.f) // PM_UpdateViewAngles clamps pitch to 16000 angle units = 87.89 deg
#define RJ_KNOCKBACK_SCALE 5.f                         // g_knockback 1000 / mass 200
#define RJ_FLIGHT_CACHE    2048

static vmCvar_t rj_nudge;
static vmCvar_t rj_delay_max;
static vmCvar_t rj_explode_offset;
static vmCvar_t rj_debug;

static cvarTable_t rj_cvars[] = {
  { &rj_nudge, "mdd_jumpshoot_overbounce_nudge", "15", CVAR_ARCHIVE_ND },
  { &rj_delay_max, "mdd_jumpshoot_overbounce_delay_max", "6", CVAR_ARCHIVE_ND },
  { &rj_explode_offset, "mdd_jumpshoot_overbounce_explode_offset", "0", CVAR_ARCHIVE_ND },
  { &rj_debug, "mdd_jumpshoot_overbounce_debug", "0", CVAR_ARCHIVE_ND },
};

static qboolean held;

//
// output: everything goes to the console when the debug cvar is on, and - with more detail - to jsob.log in
// the mod folder, so a failed use can be diagnosed afterwards without relying on what fit on screen
//
static fileHandle_t log_file;
static qboolean     log_open;

static void log_write(char const* text)
{
  if (!log_open) return;
  char   clean[1024];
  size_t n = 0;
  for (char const* c = text; *c && n < sizeof(clean) - 1; ++c)
  {
    if (c[0] == '^' && c[1] >= '0' && c[1] <= '9')
    {
      ++c; // colour code
      continue;
    }
    clean[n++] = *c;
  }
  trap_FS_Write(clean, (int32_t)n, log_file);
}

static void log_begin(void)
{
  if (log_open || !rj_debug.integer) return;
  log_open = trap_FS_FOpenFile("jsob.log", &log_file, FS_APPEND) >= 0 && log_file;
}

static void log_end(void)
{
  if (!log_open) return;
  trap_FS_FCloseFile(log_file);
  log_open = qfalse;
}

static void append(char* dst, size_t size, char const* src)
{
  size_t n = strlen(dst);
  while (*src && n + 1 < size) dst[n++] = *src++;
  dst[n] = 0;
}

// value of `key` in an info string ("\\key\\value\\key\\value")
static char const* info_value(char const* info, char const* key)
{
  static char  value[128];
  size_t const klen = strlen(key);
  value[0]          = 0;
  for (char const* s = info; (s = strchr(s, '\\')) != NULL;)
  {
    ++s;
    char const* const eq = strchr(s, '\\');
    if (!eq) break;
    char const* const end = strchr(eq + 1, '\\');
    size_t const      n   = end ? (size_t)(end - eq - 1) : strlen(eq + 1);
    if ((size_t)(eq - s) == klen && !strncmp(s, key, klen))
    {
      size_t const m = n < sizeof(value) - 1 ? n : sizeof(value) - 1;
      memcpy(value, eq + 1, m);
      value[m] = 0;
      break;
    }
    if (!end) break;
    s = end;
  }
  return value;
}

// Frame-level record: what the client can see of how its frames, its usercmds and the server's frames fall
// against each other. Kept for every frame so the frames leading up to a jump can be written out with it.
typedef struct
{
  int32_t cg_time, real_ms, snap_server_time, snap_command_time, cmd_num, cmd_time;
} frame_rec_t;

#define RJ_RING 64
static frame_rec_t ring[RJ_RING];
static int32_t     ring_count;
static int32_t     frames_to_log;

static void log_write(char const* text);

static void ring_line(frame_rec_t const* r)
{
  log_write(vaf(
    "  frame cg.time %i real %i | snapshot serverTime %i commandTime %i | usercmd %i time %i\n",
    r->cg_time,
    r->real_ms,
    r->snap_server_time,
    r->snap_command_time,
    r->cmd_num,
    r->cmd_time));
}

static void ring_record(void)
{
  frame_rec_t* const r    = &ring[ring_count++ % RJ_RING];
  snapshot_t const*  snap = getSnap();
  usercmd_t          c;
  r->cg_time           = cg.time;
  r->real_ms           = trap_Milliseconds();
  r->snap_server_time  = snap->serverTime;
  r->snap_command_time = snap->ps.commandTime;
  r->cmd_num           = trap_GetCurrentCmdNumber();
  r->cmd_time          = trap_GetUserCmd(r->cmd_num, &c) ? c.serverTime : 0;
  if (frames_to_log > 0)
  {
    --frames_to_log;
    ring_line(r);
  }
}

// the frames before now, then keep logging the next ones
static void ring_dump(int32_t before, int32_t after)
{
  if (before > ring_count) before = ring_count;
  if (before > RJ_RING) before = RJ_RING;
  log_write("  frames leading up to the jump:\n");
  for (int32_t i = ring_count - before; i < ring_count; ++i) ring_line(&ring[i % RJ_RING]);
  log_write("  frames from the jump on:\n");
  frames_to_log = after;
}

// console (debug) + log
static void out(char const* text)
{
  if (rj_debug.integer) trap_Print(text);
  log_write(text);
}

// always on the console: things the player has to know even without the debug cvar
static void tell(char const* text)
{
  trap_Print(text);
  log_write(text);
}

static vec3_t const player_mins = { -15, -15, -24 };

typedef struct
{
  vec3_t origin;
  vec3_t velocity;
} state_t;

typedef enum
{
  LAND_UNKNOWN, // hit a wall / ceiling, or never came down
  LAND_NORMAL,
  LAND_OVERBOUNCE,
} landing_t;

typedef struct
{
  qboolean  valid;
  int32_t   delay;       // usercmds between the jump usercmd and the fire usercmd
  int32_t   nudge;       // pitch change in usercmd angle units
  int32_t   nudge_yaw;   // yaw change in usercmd angle units
  int32_t   explode_cmd; // usercmd index (jump = 0) after which the blast is applied
  int32_t   knockback;
  vec3_t    blast;
  qboolean  certain; // the blast timing doesn't depend on the server frame phase (see rocket_impact)
  landing_t landing;
  int32_t   land_cmd; // usercmd index of the landing
  float     apex;     // above the starting height
  float     land_speed;
  vec3_t    land; // origin at the landing
} candidate_t;

// everything the search needs about "now"
typedef struct
{
  playerState_t ps;
  usercmd_t     cmd;       // movement keys assumed held throughout
  int32_t       jump_hold; // usercmds +moveup stays down (changes PM_CmdScale while it is)
  vec3_t        maxs;
  float         start_z;
  int32_t       server_msec;
  qboolean      synchronous;   // g_synchronousClients 1: usercmds are run inside the server frame
  float         splash_damage; // of the weapon held
  float         splash_radius;
  uint32_t      reachable;       // bit d: some usercmd can end exactly d slots after a jump sent within a few frames
  state_t       pre[RJ_MAX_PRE]; // state after usercmd i, no explosion
  int32_t       num_pre;
} world_t;

static world_t w;

// The floor the overbounce is meant for, fixed when the key goes down.
typedef struct
{
  qboolean other;   // not the floor the player stands on
  vec3_t   point;   // where the crosshair met it
  float    stand_z; // origin height of a player standing on it
} target_t;

static target_t aimed;
static float    home_yaw;        // the player's own view yaw, which the view returns to after the shot
static int32_t  sim_restore_cmd; // usercmd index from which a simulated flight has the view back there

static qboolean on_target(float land_z)
{
  return fabsf(land_z - aimed.stand_z) < RJ_TARGET_TOL;
}

//
// movement
//

static void air_accelerate(state_t* s, int32_t cmd_index)
{
  usercmd_t cmd = w.cmd;
  cmd.upmove    = cmd_index < w.jump_hold ? 127 : 0;
  if (!cmd.forwardmove && !cmd.rightmove) return;

  // the movement keys act along the view: the turned one until the shot is out, the player's own after
  vec3_t angles, forward, right, wishvel, wishdir;
  VectorCopy(w.ps.viewangles, angles);
  if (cmd_index >= sim_restore_cmd) angles[YAW] = home_yaw;
  AngleVectors(angles, forward, right, NULL);
  forward[2] = 0;
  right[2]   = 0;
  VectorNormalize(forward);
  VectorNormalize(right);
  for (int32_t i = 0; i < 2; ++i) wishvel[i] = forward[i] * cmd.forwardmove + right[i] * cmd.rightmove;
  wishvel[2] = 0;
  VectorCopy(wishvel, wishdir);
  float const wishspeed = VectorNormalize(wishdir) * PM_CmdScale(&w.ps, &cmd);

  // PM_Accelerate(wishdir, wishspeed, pm_airaccelerate)
  float const addspeed = wishspeed - DotProduct(s->velocity, wishdir);
  if (addspeed <= 0) return;
  float accelspeed = pm_airaccelerate * pm_frametime * wishspeed;
  if (accelspeed > addspeed) accelspeed = addspeed;
  VectorMA(s->velocity, accelspeed, wishdir, s->velocity);
}

typedef enum
{
  MOVE_AIR,     // still flying
  MOVE_GROUND,  // the move ended inside the ground trace without touching anything
  MOVE_LANDED,  // the move hit walkable ground
  MOVE_BLOCKED, // the move hit something else
} move_t;

// One airborne usercmd: PM_AirMove + PM_SlideMove with gravity, the ground trace, the velocity snap.
static move_t air_move(state_t* s, int32_t cmd_index)
{
  air_accelerate(s, cmd_index);

  float const end_vz = s->velocity[2] - (float)w.ps.gravity * pm_frametime;
  vec3_t      move, end;
  VectorCopy(s->velocity, move);
  move[2] = (s->velocity[2] + end_vz) * .5f;
  VectorMA(s->origin, pm_frametime, move, end);

  trace_t tr;
  trap_CM_BoxTrace(&tr, s->origin, end, player_mins, w.maxs, 0, MASK_PLAYERSOLID);
  if (tr.fraction < 1.f)
  {
    VectorCopy(tr.endpos, s->origin);
    s->velocity[2] = end_vz;
    return tr.plane.normal[2] >= MIN_WALK_NORMAL ? MOVE_LANDED : MOVE_BLOCKED;
  }
  VectorCopy(end, s->origin);
  s->velocity[2] = end_vz;

  // PM_GroundTrace
  vec3_t point;
  VectorCopy(s->origin, point);
  point[2] -= .25f;
  trap_CM_BoxTrace(&tr, s->origin, point, player_mins, w.maxs, 0, MASK_PLAYERSOLID);
  if (
    tr.fraction < 1.f && tr.plane.normal[2] >= MIN_WALK_NORMAL &&
    !(s->velocity[2] > 0 && DotProduct(s->velocity, tr.plane.normal) > 10))
  {
    return MOVE_GROUND;
  }

  trap_SnapVector(s->velocity);
  return MOVE_AIR;
}

// One grounded pmove on flat ground: PM_Friction + PM_WalkMove, exactly as far as it goes when nothing is in
// the way. Returns qfalse when the ground isn't flat or the move is blocked - then the state after it can't be
// trusted. Checked against the server: from the state at the key press to the state in the jump usercmd, a
// few pmoves later, it reproduced 14 of 14 moving starts.
static qboolean walk_step(state_t* s)
{
  static vec3_t const up = { 0, 0, 1 };
  trace_t             tr;
  vec3_t              point;
  VectorCopy(s->origin, point);
  point[2] -= .25f;
  trap_CM_BoxTrace(&tr, s->origin, point, player_mins, w.maxs, 0, MASK_PLAYERSOLID);
  if (tr.fraction == 1.f || tr.plane.normal[2] < .999f) return qfalse;

  // PM_Friction
  {
    vec3_t vec;
    VectorCopy(s->velocity, vec);
    vec[2]            = 0;
    float const speed = VectorLength(vec);
    if (speed < 1)
    {
      s->velocity[0] = 0;
      s->velocity[1] = 0;
    }
    else
    {
      float const control  = speed < pm_stopspeed ? pm_stopspeed : speed;
      float       newspeed = speed - control * pm_friction * pm_frametime;
      if (newspeed < 0) newspeed = 0;
      VectorScale(s->velocity, newspeed / speed, s->velocity);
    }
  }

  // PM_WalkMove
  usercmd_t cmd = w.cmd;
  cmd.upmove    = 0;
  if (cmd.forwardmove || cmd.rightmove)
  {
    vec3_t forward, right, wishvel, wishdir;
    AngleVectors(w.ps.viewangles, forward, right, NULL);
    // PM_ClipVelocity(dir, groundnormal, dir, OVERCLIP) on a flat floor
    forward[2] -= forward[2] < 0 ? forward[2] * OVERCLIP : forward[2] / OVERCLIP;
    right[2] -= right[2] < 0 ? right[2] * OVERCLIP : right[2] / OVERCLIP;
    VectorNormalize(forward);
    VectorNormalize(right);
    for (int32_t i = 0; i < 3; ++i) wishvel[i] = forward[i] * cmd.forwardmove + right[i] * cmd.rightmove;
    VectorCopy(wishvel, wishdir);
    float const wishspeed = VectorNormalize(wishdir) * PM_CmdScale(&w.ps, &cmd);
    float const addspeed  = wishspeed - DotProduct(s->velocity, wishdir);
    if (addspeed > 0)
    {
      float accelspeed = pm_accelerate * pm_frametime * wishspeed;
      if (accelspeed > addspeed) accelspeed = addspeed;
      VectorMA(s->velocity, accelspeed, wishdir, s->velocity);
    }
  }
  {
    float const vel     = VectorLength(s->velocity);
    float const backoff = DotProduct(s->velocity, up);
    s->velocity[2] -= backoff < 0 ? backoff * OVERCLIP : backoff / OVERCLIP;
    VectorNormalize(s->velocity);
    VectorScale(s->velocity, vel, s->velocity);
  }
  if (s->velocity[0] || s->velocity[1])
  {
    vec3_t end;
    VectorMA(s->origin, pm_frametime, s->velocity, end);
    trap_CM_BoxTrace(&tr, s->origin, end, player_mins, w.maxs, 0, MASK_PLAYERSOLID);
    if (tr.fraction < 1.f) return qfalse;
    VectorCopy(end, s->origin);
  }
  trap_SnapVector(s->velocity);
  return qtrue;
}

// States after the jump usercmd (index 0) and every usercmd after it, as if no rocket were fired.
static void simulate_pre(void)
{
  state_t s;
  VectorCopy(w.ps.origin, s.origin);
  VectorCopy(w.ps.velocity, s.velocity);
  s.velocity[2]   = JUMP_VELOCITY; // PM_CheckJump
  w.num_pre       = 0;
  sim_restore_cmd = RJ_MAX_PRE + RJ_MAX_FLIGHT; // not before the blast
  for (int32_t i = 0; i < RJ_MAX_PRE; ++i)
  {
    if (air_move(&s, i) != MOVE_AIR) break; // ceiling, wall or already back down: nothing usable beyond
    w.pre[w.num_pre++] = s;
  }
}

//
// rocket
//

// Follow a rocket fired from state `s` with `pitch`. Returns the server frame it explodes in (1 = the first
// frame after the fire usercmd was run) and the blast origin, or 0.
// The muzzle point is computed from the truncated origin (vanilla: CalcMuzzlePoint uses s.pos.trBase), which
// the server's blast points confirm; the exact-origin variant is only evaluated for the debug output.
static qboolean muzzle_from_exact_origin;

// *certain (optional) is set when the rocket lands within the 50 ms prestep distance: then it explodes in the
// first server frame after the shot whatever the frame phase. Past that, whether the blast comes one usercmd
// earlier or later depends on how server frames fall between usercmds, which is not modelled exactly yet.
static int32_t rocket_impact(state_t const* s, float pitch, float yaw, vec3_t blast, qboolean* certain)
{
  if (certain) *certain = qfalse;
  playerState_t fps = w.ps;
  VectorCopy(s->origin, fps.origin);
  VectorCopy(s->velocity, fps.velocity);
  fps.viewangles[PITCH] = pitch;
  fps.viewangles[YAW]   = yaw;

  gentity_t ent;
  memset(&ent, 0, sizeof(ent));
  BG_PlayerStateToEntityState(&fps, &ent.s, !muzzle_from_exact_origin);
  VectorCopy(ent.s.pos.trBase, ent.r.currentOrigin);
  gentity_t m;
  memset(&m, 0, sizeof(m));
  FireWeapon(&fps, &m, &ent);
  if (m.s.pos.trType != TR_LINEAR) return 0;
  w.splash_damage = (float)m.splashDamage;
  w.splash_radius = (float)m.splashRadius;

  vec3_t prev;
  VectorCopy(m.s.pos.trBase, prev);
  {
    vec3_t  pos;
    trace_t tr;
    VectorMA(m.s.pos.trBase, (float)RJ_PRESTEP_MSEC * .001f, m.s.pos.trDelta, pos);
    trap_CM_BoxTrace(&tr, prev, pos, NULL, NULL, 0, MASK_SHOT);
    if (tr.fraction < 1.f && certain) *certain = qtrue;
  }
  for (int32_t k = 1; k <= RJ_MAX_MISSILE; ++k)
  {
    // BG_EvaluateTrajectory at level.time: the missile was stamped level.time - 50 when it was fired.
    // Normally the usercmd is run between two server frames, so the first step comes a frame later; with
    // g_synchronousClients 1 the usercmd is run inside G_RunFrame, before the entity loop reaches the new
    // missile, which is therefore stepped in that same frame with only the prestep behind it.
    float const dt = (float)(RJ_PRESTEP_MSEC + (w.synchronous ? k - 1 : k) * w.server_msec) * .001f;
    vec3_t      pos;
    VectorMA(m.s.pos.trBase, dt, m.s.pos.trDelta, pos);
    trace_t tr;
    trap_CM_BoxTrace(&tr, prev, pos, NULL, NULL, 0, MASK_SHOT);
    if (tr.fraction < 1.f)
    {
      // SnapVectorTowards(trace->endpos, ent->s.pos.trBase)
      for (int32_t i = 0; i < 3; ++i)
        blast[i] = m.s.pos.trBase[i] <= tr.endpos[i] ? (float)(int32_t)tr.endpos[i]
                                                     : (float)((int32_t)tr.endpos[i] + 1);
      return k;
    }
    VectorCopy(pos, prev);
  }
  return 0;
}

// G_RadiusDamage + G_Damage's knockback on the player in state `s`. Returns the knockback points.
static int32_t apply_blast(state_t* s, vec3_t const blast)
{
  // Measured against the server (33 of 33 blasts in one log): the amount comes from the distance to the box
  // linked at the TRUNCATED origin - vanilla's "snapped origin for linking" - while the direction is taken
  // from the EXACT origin. Using the exact origin for both got the amount wrong whenever the truncation
  // moved the box across a whole-point boundary.
  vec3_t linked, v, dir;
  VectorCopy(s->origin, linked);
  SnapVector(linked);

  for (int32_t i = 0; i < 3; ++i)
  {
    float const absmin = linked[i] + player_mins[i] - 1;
    float const absmax = linked[i] + w.maxs[i] + 1;
    if (blast[i] < absmin)
      v[i] = absmin - blast[i];
    else if (blast[i] > absmax)
      v[i] = blast[i] - absmax;
    else
      v[i] = 0;
  }
  float const dist = VectorLength(v);
  if (w.splash_radius <= 0 || dist >= w.splash_radius) return 0;

  int32_t const knockback = (int32_t)(w.splash_damage * (1.f - dist / w.splash_radius));
  if (knockback <= 0) return 0;

  VectorSubtract(s->origin, blast, dir);
  dir[2] += 24;
  VectorNormalize(dir);
  VectorMA(s->velocity, RJ_KNOCKBACK_SCALE * (float)knockback, dir, s->velocity);
  return knockback;
}

//
// flight after the blast, cached: many candidates share the same explosion
//

typedef struct
{
  int32_t   explode_cmd;
  vec3_t    blast;
  int32_t   yaw_key; // yaw the flight was simulated with, where that matters (movement keys held)
  int32_t   knockback;
  qboolean  flown; // qfalse: ruled out by the vertical check alone, the landing was never simulated
  landing_t landing;
  int32_t   land_cmd;
  float     apex;
  float     land_speed;
  vec3_t    land;
} flight_t;

static flight_t flights[RJ_FLIGHT_CACHE];
static int32_t  num_flights;

// post[] (optional) receives the states after each usercmd following the explosion
static void fly(state_t s, int32_t explode_cmd, flight_t* f, state_t* post, int32_t* num_post)
{
  f->flown        = qtrue;
  f->landing      = LAND_UNKNOWN;
  f->land_cmd     = 0;
  f->apex         = s.origin[2] - w.start_z;
  f->land_speed   = 0;
  sim_restore_cmd = explode_cmd + RJ_RESTORE_LAG;
  for (int32_t i = 1; i <= RJ_MAX_FLIGHT; ++i)
  {
    float const  vz = s.velocity[2];
    move_t const r  = air_move(&s, explode_cmd + i);
    if (post && num_post && *num_post < RJ_MAX_POST) post[(*num_post)++] = s;
    if (s.origin[2] - w.start_z > f->apex) f->apex = s.origin[2] - w.start_z;
    if (r == MOVE_AIR) continue;
    f->land_cmd   = explode_cmd + i;
    f->land_speed = -s.velocity[2];
    VectorCopy(s.origin, f->land);
    if (r == MOVE_GROUND && s.velocity[2] < -RJ_OB_MIN_SPEED)
      f->landing = LAND_OVERBOUNCE;
    else if (r == MOVE_LANDED && vz < 0)
      f->landing = LAND_NORMAL;
    return;
  }
}

// Could a free fall from `s`, the state right after the blast, end as an overbounce on the floor meant? Only
// the height is followed - nothing but gravity changes velocity[2] in the air - with the arithmetic air_move
// uses, so this costs no traces. It leans toward yes: what passes is simulated against the map anyway.
static qboolean may_overbounce(state_t const* s)
{
  float z = s->origin[2], v = s->velocity[2];
  for (int32_t i = 0; i < RJ_MAX_FLIGHT; ++i)
  {
    float const end_v = v - (float)w.ps.gravity * pm_frametime;
    float const end_z = z + pm_frametime * ((v + end_v) * .5f);
    if (end_v < 0 && end_z < aimed.stand_z + .25f + .02f)
    {
      // down at the floor: within the ground trace and still fast, or through it (a normal landing)
      return end_z > aimed.stand_z - .02f && end_v < -RJ_OB_MIN_SPEED;
    }
    z = end_z;
    v = rintf(end_v);
  }
  return qfalse;
}

// One candidate: the shot `delay` usercmds after the jump, with the view turned by the given angle units from
// where it is. With full == qfalse a candidate that can't overbounce on the floor meant is not flown: it
// comes back valid, with its knockback, and landing unknown.
static candidate_t evaluate(int32_t delay, int32_t nudge, int32_t nudge_yaw, qboolean full)
{
  float const unit = 360.f / 65536.f;
  candidate_t c;
  memset(&c, 0, sizeof(c));
  c.delay     = delay;
  c.nudge     = nudge;
  c.nudge_yaw = nudge_yaw;
  if (delay >= w.num_pre) return c;

  float const   pitch = w.ps.viewangles[PITCH] + (float)nudge * unit;
  float const   yaw   = w.ps.viewangles[YAW] + (float)nudge_yaw * unit;
  int32_t const k     = rocket_impact(&w.pre[delay], pitch, yaw, c.blast, &c.certain);
  if (!k) return c;

  // usercmds the server runs between the fire usercmd and the frame the missile explodes in
  int32_t extra = k * w.server_msec / RJ_CMD_MSEC - 1 + rj_explode_offset.integer;
  if (extra < 0) extra = 0;
  c.explode_cmd = delay + extra;
  if (c.explode_cmd >= w.num_pre) return c;

  // with movement keys down the flight depends on where the view points while it is turned
  int32_t const yaw_key = (w.cmd.forwardmove || w.cmd.rightmove) ? nudge_yaw : 0;

  flight_t* f = NULL;
  for (int32_t i = 0; i < num_flights; ++i)
  {
    flight_t* const g = &flights[i];
    if (g->explode_cmd != c.explode_cmd || g->yaw_key != yaw_key || !VectorCompare(g->blast, c.blast)) continue;
    f = g;
    break;
  }

  flight_t fresh;
  if (!f)
  {
    memset(&fresh, 0, sizeof(fresh));
    fresh.explode_cmd = c.explode_cmd;
    fresh.yaw_key     = yaw_key;
    VectorCopy(c.blast, fresh.blast);
    f = num_flights < RJ_FLIGHT_CACHE ? &flights[num_flights++] : &fresh;
    if (f != &fresh) *f = fresh;
    state_t s    = w.pre[c.explode_cmd];
    f->knockback = apply_blast(&s, c.blast);
    if (f->knockback > 0 && (full || may_overbounce(&s))) fly(s, c.explode_cmd, f, NULL, NULL);
  }
  else if (full && !f->flown && f->knockback > 0)
  {
    state_t s = w.pre[c.explode_cmd];
    apply_blast(&s, c.blast);
    fly(s, c.explode_cmd, f, NULL, NULL);
  }

  c.knockback  = f->knockback;
  c.landing    = f->landing;
  c.land_cmd   = f->land_cmd;
  c.apex       = f->apex;
  c.land_speed = f->land_speed;
  VectorCopy(f->land, c.land);
  c.valid = f->knockback > 0;
  return c;
}

static int32_t delay_max(void)
{
  int32_t d = rj_delay_max.integer;
  if (d < 1) d = 1;
  if (d > RJ_MAX_DELAY) d = RJ_MAX_DELAY;
  return d;
}

//
// usercmd timing
//
// With pmove_fixed the server rounds every usercmd's time up to the pmove_msec grid and runs one pmove per
// grid slot: a usercmd falling into a slot that has already run is dropped whole, one that skips a slot runs
// two pmoves in a row. At 125 fps the usercmd times step 9, 9, 6 ms, so out of every three usercmds one runs
// one pmove, one is dropped and one runs two. Two consequences, both measured against the server:
//   - a shot fired by a usercmd that runs two pmoves leaves from the position after the SECOND one (the
//     weapon event is handled once the whole usercmd has been run), so what counts is the last slot of the
//     fire usercmd;
//   - not every jump-to-shot distance exists: only those where some usercmd ends exactly on that slot.
//
static int32_t slot_of(int32_t time)
{
  if (!cvar_getInteger("pmove_fixed")) return time;
  return (time + RJ_CMD_MSEC - 1) / RJ_CMD_MSEC * RJ_CMD_MSEC;
}

static int32_t latest_cmd_time(void)
{
  usercmd_t c;
  return trap_GetUserCmd(trap_GetCurrentCmdNumber(), &c) ? c.serverTime : 0;
}

#define RJ_PREDICT 40
#define RJ_HISTORY 12
static int32_t pred_times[RJ_PREDICT]; // [0] = the usercmd made from this frame's input (stamped cg.time), then on
static int32_t pred_period;            // length of the repeating pattern of usercmd time steps, 0 = none found

static void predict_cmd_times(void)
{
  int32_t       d[RJ_HISTORY];
  int32_t const latest = trap_GetCurrentCmdNumber();
  qboolean      have   = qtrue;
  for (int32_t i = 0; i < RJ_HISTORY; ++i)
  {
    usercmd_t a, b;
    if (!trap_GetUserCmd(latest - RJ_HISTORY + i, &a) || !trap_GetUserCmd(latest - RJ_HISTORY + i + 1, &b))
    {
      have = qfalse;
      break;
    }
    d[i] = b.serverTime - a.serverTime;
  }
  // The steps repeat with a short period (9, 9, 6 at 125 fps). Take, for each position in the cycle, the
  // step seen most often there, so that a hitch or two in the history (a long frame, such as the one our own
  // search causes) doesn't hide the pattern.
  int32_t cycle[4] = { RJ_CMD_MSEC, RJ_CMD_MSEC, RJ_CMD_MSEC, RJ_CMD_MSEC };
  pred_period      = 0;
  for (int32_t p = 1; have && p <= 4 && !pred_period; ++p)
  {
    int32_t mode[4], matches = 0;
    for (int32_t phase = 0; phase < p; ++phase)
    {
      int32_t best_count = 0;
      mode[phase]        = RJ_CMD_MSEC;
      for (int32_t i = phase; i < RJ_HISTORY; i += p)
      {
        int32_t count = 0;
        for (int32_t k = phase; k < RJ_HISTORY; k += p) count += d[k] == d[i];
        if (count > best_count)
        {
          best_count  = count;
          mode[phase] = d[i];
        }
      }
      matches += best_count;
    }
    if (matches >= RJ_HISTORY - 2)
    {
      pred_period = p;
      memcpy(cycle, mode, sizeof(cycle));
    }
  }
  pred_times[0] = cg.time;
  for (int32_t j = 1; j < RJ_PREDICT; ++j)
    pred_times[j] = pred_times[j - 1] + (pred_period ? cycle[(RJ_HISTORY + j) % pred_period] : RJ_CMD_MSEC);
}

// If the jump goes out with predicted usercmd `start` (0 = this frame's), does a later usercmd end exactly
// `delay` slots after the jump? Needs predict_cmd_times().
static qboolean lines_up(int32_t start, int32_t delay)
{
  int32_t C = slot_of(start ? pred_times[start - 1] : latest_cmd_time());
  // usercmds before `start` that are not dropped advance the server's command time
  int32_t const s0 = slot_of(pred_times[start]);
  if (s0 <= C) return qfalse; // the jump usercmd itself would be dropped
  int32_t const target = C + RJ_CMD_MSEC + delay * RJ_CMD_MSEC;
  C                    = s0;
  for (int32_t j = start + 1; j < RJ_PREDICT; ++j)
  {
    int32_t const sj = slot_of(pred_times[j]);
    if (sj <= C) continue; // dropped
    if (sj == target) return qtrue;
    if (sj > target) return qfalse; // the slot is passed over inside a two-pmove usercmd
    C = sj;
  }
  return qfalse;
}

#define RJ_MAX_WAIT 6 // frames the jump may be held back to find a line-up

static uint32_t reachable_delays(void)
{
  if (!cvar_getInteger("pmove_fixed")) return ~0u;
  predict_cmd_times();
  uint32_t mask = 0;
  for (int32_t d = 1; d <= RJ_MAX_DELAY; ++d)
    for (int32_t f = 0; f < RJ_MAX_WAIT; ++f)
      if (lines_up(f, d))
      {
        mask |= 1u << d;
        break;
      }
  return mask ? mask : ~0u; // no pattern to go by: don't exclude anything
}

// Snapshot the present and prepare the shared simulation.
static void capture_state(playerState_t const* ps, state_t const* start, int32_t jump_hold)
{
  static state_t   last_start;
  static usercmd_t last_cmd;
  static int32_t   last_hold = -1;

  memset(&w, 0, sizeof(w));
  w.ps = *ps;
  VectorCopy(start->origin, w.ps.origin);
  VectorCopy(start->velocity, w.ps.velocity);
  trap_GetUserCmd(trap_GetCurrentCmdNumber(), &w.cmd);
  w.jump_hold = jump_hold;
  VectorSet(w.maxs, 15, 15, (ps->pm_flags & PMF_DUCKED) ? 16 : 32);
  w.start_z = start->origin[2];

  // server frame length: known offline, assumed equal to the usercmd length online
  w.server_msec = RJ_CMD_MSEC;
  if (cvar_getInteger("sv_running"))
  {
    int32_t const fps = cvar_getInteger("sv_fps");
    if (fps > 0) w.server_msec = 1000 / fps;
  }
  w.synchronous = cvar_getInteger("g_synchronousClients") != 0;
  w.reachable   = ~0u;

  // flights depend only on where the jump starts and on the keys: keep them when neither changed
  if (
    last_hold != jump_hold || !VectorCompare(last_start.origin, start->origin) ||
    !VectorCompare(last_start.velocity, start->velocity) || last_cmd.forwardmove != w.cmd.forwardmove ||
    last_cmd.rightmove != w.cmd.rightmove)
    num_flights = 0;
  last_start = *start;
  last_cmd   = w.cmd;
  last_hold  = jump_hold;
  simulate_pre();

  // splash damage and radius of the weapon held
  {
    vec3_t blast;
    rocket_impact(start, w.ps.viewangles[PITCH], w.ps.viewangles[YAW], blast, NULL);
  }
}

static void capture(playerState_t const* ps, int32_t jump_hold)
{
  state_t now;
  VectorCopy(ps->origin, now.origin);
  VectorCopy(ps->velocity, now.velocity);
  capture_state(ps, &now, jump_hold);
  w.reachable = reachable_delays();
}

static qboolean better(candidate_t const* c, candidate_t const* than)
{
  if (!c->valid || c->landing != LAND_OVERBOUNCE || !on_target(c->land[2])) return qfalse;
  if (!than->valid) return qtrue;
  if (c->certain != than->certain) return c->certain;
  return c->land_speed > than->land_speed + .01f;
}

// Height of the eye above the floor the player stands on, for turning angle steps into distances there.
static float eye_height(void)
{
  return (float)w.ps.viewheight - player_mins[2];
}

// Angle units that move the impact of a shot at `pitch` by `dist` units along the floor, toward or away from
// the player.
static int32_t pitch_step(float pitch, float dist)
{
  float const sp    = sinf(DEG2RAD(pitch));
  float const rad   = dist * sp * sp / eye_height();
  int32_t     units = (int32_t)(rad * (65536.f / (2.f * (float)M_PI)));
  if (units < RJ_NUDGE_STEP) units = RJ_NUDGE_STEP;
  return units;
}

// Angle units that move it by one unit sideways.
static int32_t yaw_step(float pitch)
{
  float const tp = tanf(DEG2RAD(pitch));
  float       r  = tp > .01f ? eye_height() / tp : 1e6f; // how far out the shot meets the floor
  if (r < 1) r = 1;
  int32_t units = (int32_t)(65536.f / (2.f * (float)M_PI) / r);
  if (units < RJ_NUDGE_STEP) units = RJ_NUDGE_STEP;
  return units;
}

// The best overbounce on the floor meant, searching outward from the present view: the pitch up to max_nudge
// units either way and, with vary_yaw, the yaw RJ_YAW_STEPS steps either way. The search goes ring by ring,
// a ring being one pitch offset with every yaw offset and delay, and stops after the first ring that holds
// an overbounce whose timing is certain: the rings further out push less straight and land softer.
// *best_plain receives the highest jump at the exact view regardless of the landing.
static candidate_t search(int32_t max_nudge, qboolean vary_yaw, candidate_t* best_plain)
{
  candidate_t best;
  memset(&best, 0, sizeof(best));
  if (best_plain) memset(best_plain, 0, sizeof(*best_plain));

  float const unit = 360.f / 65536.f;
  // movement on the ground does not care about the pitch, so a moving player's search is exact in it and may
  // step finely; standing still the yaw is free as well and the steps follow the one-unit grid blasts snap to
  int32_t const step_units = pitch_step(w.ps.viewangles[PITCH], vary_yaw ? .5f : .25f);

  for (int32_t step = 0; step * step_units <= max_nudge; ++step)
  {
    for (int32_t sign = 1; sign >= -1; sign -= 2)
    {
      if (step == 0 && sign < 0) continue;
      int32_t const nudge = sign * step * step_units;
      float const   pitch = w.ps.viewangles[PITCH] + (float)nudge * unit;
      // the exact view is always a candidate; a nudge can't push the view past the engine's pitch clamp
      if (nudge != 0 && fabsf(pitch) > RJ_PITCH_LIMIT) continue;
      // one unit sideways is a different angle on every ring
      int32_t const yaw_units = yaw_step(pitch);
      int32_t       yaw_steps = 0;
      if (vary_yaw && max_nudge > 0)
      {
        yaw_steps = 32768 / yaw_units; // no further than straight behind
        if (yaw_steps > RJ_YAW_STEPS) yaw_steps = RJ_YAW_STEPS;
      }
      for (int32_t y = 0; y <= 2 * yaw_steps; ++y)
      {
        // 0, +1, -1, +2, -2, ...
        int32_t const  nudge_yaw = (y & 1 ? (y + 1) / 2 : -(y / 2)) * yaw_units;
        qboolean const exact     = nudge == 0 && nudge_yaw == 0;
        for (int32_t d = 1; d <= delay_max(); ++d)
        {
          if (!(w.reachable & (1u << d))) continue; // no usercmd will end on that slot
          candidate_t const c = evaluate(d, nudge, nudge_yaw, exact && best_plain != NULL);
          if (!c.valid) continue;
          if (best_plain && exact && (!best_plain->valid || c.apex > best_plain->apex)) *best_plain = c;
          if (better(&c, &best)) best = c;
        }
      }
    }
    if (best.valid && best.certain) break;
  }
  return best;
}

//
// execution
//

typedef enum
{
  RJ_IDLE,
  RJ_AIMING, // the view is being turned to the aim; the search starts from what it then is
  RJ_ARMED,  // plan fixed, waiting for a frame whose usercmd opens a new pmove slot to jump in
  RJ_JUMPED, // jump sent, waiting for the slot the shot belongs in
  RJ_ACTIVE, // jump and shot are out
} rj_state_t;

static rj_state_t state;
static int32_t    frame_counter;
static qboolean   was_held;
static int32_t    state_time;
static int32_t    attempts;

static int32_t  applied[2]; // usercmd angle units currently added to the player's view: [PITCH], [YAW]
static int32_t  fine[2];    // the part of that which the search added on top of the aim
static char     saved_pitchspeed[MAX_CVAR_VALUE_STRING];
static char     saved_yawspeed[MAX_CVAR_VALUE_STRING];
static char     saved_anglespeedkey[MAX_CVAR_VALUE_STRING];
static qboolean look_saved;

// what was predicted for the jump in progress, for the report
static candidate_t plan;
static state_t     plan_states[RJ_MAX_PRE + RJ_MAX_POST];
static int32_t     plan_num_states;
static state_t     plan_pre[RJ_MAX_PRE]; // the same jump without any blast, to spot when the blast really came
static int32_t     plan_num_pre;
static vec3_t      plan_blast_alt; // blast point if the muzzle were computed from the exact origin
static int32_t     plan_slot;      // pmove slot the jump has to happen in (pmove_fixed), 0 = any
static float       plan_pitch;     // view pitch the plan was evaluated at
static int32_t     plan_jump_hold;
static int32_t     plan_jump_time;  // slot (see slot_of) of the usercmd the jump happened in, 0 until seen
static int32_t     plan_fire_time;  // same for the shot
static int32_t     plan_go_cmd;     // usercmd number current when the jump was sent
static int32_t     plan_jump_frame; // frame counter when the jump was sent
static qboolean    reported_fire, reported_blast, reported_landing, restore_done;

// diagnosis of the run in progress
static float     wanted_pitch; // view the search asked for (after the nudge)
static float     wanted_yaw;
static usercmd_t track_ref; // the jump usercmd: view and movement keys everything else is compared with
static qboolean  track_have_ref;
static int32_t   track_cmd;       // last usercmd number logged
static int32_t   track_snap_time; // commandTime of the last snapshot logged
static int32_t   diverged_at;     // first usercmd index at which the server left the predicted path, -1 = never
static qboolean  timing_off, blast_mismatch, view_changed, keys_changed;

// One exact turn costs one frame: CL_AdjustAngles adds 0.001 * frametime * speed * (msec / frame_msec), and
// with a 1 ms key press the frame times are meant to cancel. They don't always (about one pulse in five came
// out at roughly an eighth of the turn), so the turn is closed-loop: pulse, read the angles the usercmds
// really carry, pulse the remainder, until it is exact. Pitch goes through +lookup / +lookdown and
// cl_pitchspeed, yaw through +left / +right and cl_yawspeed.
static int32_t  turn_target[2]; // usercmd angles (0..65535) the view has to end on
static qboolean turn_active;
static int32_t  turn_tries, turn_frame;

static int32_t latest_cmd_angle(int32_t axis)
{
  usercmd_t c;
  return trap_GetUserCmd(trap_GetCurrentCmdNumber(), &c) ? (c.angles[axis] & 65535) : 0;
}

static void turn_pulse(int32_t pitch_units, int32_t yaw_units)
{
  if (!look_saved)
  {
    trap_Cvar_VariableStringBuffer("cl_pitchspeed", saved_pitchspeed, sizeof(saved_pitchspeed));
    trap_Cvar_VariableStringBuffer("cl_yawspeed", saved_yawspeed, sizeof(saved_yawspeed));
    trap_Cvar_VariableStringBuffer("cl_anglespeedkey", saved_anglespeedkey, sizeof(saved_anglespeedkey));
    look_saved = qtrue;
  }
  trap_Cvar_Set("cl_anglespeedkey", "1");
  if (pitch_units)
  {
    trap_Cvar_Set("cl_pitchspeed", vaf("%.6f", (float)abs(pitch_units) * (360.f / 65536.f) * 1000.f));
    pulse_key(pitch_units > 0 ? K_LOOKDOWN : K_LOOKUP, 1); // +lookdown increases pitch
  }
  if (yaw_units)
  {
    trap_Cvar_Set("cl_yawspeed", vaf("%.6f", (float)abs(yaw_units) * (360.f / 65536.f) * 1000.f));
    pulse_key(yaw_units > 0 ? K_LEFT : K_RIGHT, 1); // +left increases yaw
  }
  turn_frame = frame_counter;
}

// Turn the view by these angle units from where it is now.
static void turn_view(int32_t pitch_units, int32_t yaw_units)
{
  if (!pitch_units && !yaw_units) return;
  turn_target[PITCH] = (latest_cmd_angle(PITCH) + pitch_units) & 65535;
  turn_target[YAW]   = (latest_cmd_angle(YAW) + yaw_units) & 65535;
  turn_active        = qtrue;
  turn_tries         = 0;
  applied[PITCH] += pitch_units;
  applied[YAW] += yaw_units;
  turn_pulse(pitch_units, yaw_units);
}

// Back to the view the player had.
static void turn_home(void)
{
  turn_view(-applied[PITCH], -applied[YAW]);
  fine[PITCH] = fine[YAW] = 0;
}

static qboolean view_is_home(void)
{
  return applied[PITCH] == 0 && applied[YAW] == 0;
}

// Every frame: finish a turn in progress. Returns qtrue while one is still being corrected.
static qboolean turn_update(void)
{
  if (!turn_active) return qfalse;
  if (frame_counter - turn_frame < 2) return qtrue; // let the pulse reach a usercmd
  int32_t const rest_pitch = (int16_t)(turn_target[PITCH] - latest_cmd_angle(PITCH));
  int32_t const rest_yaw   = (int16_t)(turn_target[YAW] - latest_cmd_angle(YAW));
  if ((rest_pitch == 0 && rest_yaw == 0) || ++turn_tries > 8)
  {
    if (rest_pitch != 0 || rest_yaw != 0)
      out(vaf(
        "^3[jsob] ^1view turn still %i / %i units off (pitch / yaw) after 8 corrections^3\n", rest_pitch, rest_yaw));
    turn_active = qfalse;
    return qfalse;
  }
  log_write(vaf("  view turn: %i / %i units left, correcting (try %i)\n", rest_pitch, rest_yaw, turn_tries));
  turn_pulse(rest_pitch, rest_yaw);
  return qtrue;
}

static void restore_look_cvars(void)
{
  if (!look_saved) return;
  trap_Cvar_Set("cl_pitchspeed", saved_pitchspeed);
  trap_Cvar_Set("cl_yawspeed", saved_yawspeed);
  trap_Cvar_Set("cl_anglespeedkey", saved_anglespeedkey);
  look_saved = qfalse;
}

static void describe(char const* what, candidate_t const* c)
{
  out(vaf(
    "^3[jsob] %s: shot %i cmds after the jump, pitch %+.2f yaw %+.2f deg, blast %i pts after cmd %i (%s), apex %.1f, %s at "
    "cmd %i (%.0f ups)\n",
    what,
    c->delay,
    (float)c->nudge * (360.f / 65536.f),
    (float)c->nudge_yaw * (360.f / 65536.f),
    c->knockback,
    c->explode_cmd,
    c->certain ? "timing certain" : "^1timing depends on the frame phase^3",
    c->apex,
    c->landing == LAND_OVERBOUNCE ? "OVERBOUNCE"
    : c->landing == LAND_NORMAL   ? "normal landing"
                                  : "landing unknown",
    c->land_cmd,
    c->land_speed));
}

// Fix the plan for candidate `c` (already evaluated against the current view); the keys follow from the
// state machine, slot by slot.
static void set_plan(candidate_t const* c)
{
  plan            = *c;
  plan_pitch      = w.ps.viewangles[PITCH];
  plan_jump_hold  = w.jump_hold;
  plan_num_states = 0;
  plan_num_pre    = w.num_pre;
  memcpy(plan_pre, w.pre, sizeof(plan_pre));
  for (int32_t i = 0; i <= c->explode_cmd && i < w.num_pre; ++i) plan_states[plan_num_states++] = w.pre[i];
  {
    state_t  s = w.pre[c->explode_cmd];
    flight_t f;
    int32_t  n = 0;
    memset(&f, 0, sizeof(f));
    apply_blast(&s, c->blast);
    fly(s, c->explode_cmd, &f, plan_states + plan_num_states, &n);
    plan_num_states += n;
  }
  // where the blast would be under the other muzzle model, for the debug comparison
  muzzle_from_exact_origin = qtrue;
  VectorClear(plan_blast_alt);
  rocket_impact(&w.pre[c->delay], plan_pitch, w.ps.viewangles[YAW], plan_blast_alt, NULL);
  muzzle_from_exact_origin = qfalse;
}

// Reset the per-run bookkeeping; called when the jump is sent.
static void begin_run(void)
{
  plan_jump_time  = 0;
  plan_fire_time  = 0;
  track_have_ref  = qfalse;
  track_cmd       = trap_GetCurrentCmdNumber();
  track_snap_time = 0;
  diverged_at     = -1;
  timing_off = blast_mismatch = view_changed = keys_changed = qfalse;
  reported_fire                                             = qfalse;
  reported_blast                                            = qfalse;
  reported_landing                                          = qfalse;
  restore_done                                              = qfalse;
}

// Jump hold in usercmds. Always longer than the longest delay, so the release can never fall on the usercmd
// the shot goes out in (the input layer would slide it by one and the simulated hold would be wrong), and
// the shot is always pressed while jump is still down, which lets the input layer stagger the two releases.
static int32_t roll_jump_hold(void)
{
  int32_t const dt = input_dt();
  return delay_max() + (input_stagger() + dt - 1) / dt;
}

static qboolean ready(playerState_t const* ps, qboolean say)
{
  char const* why = NULL;
  if (ps->groundEntityNum == ENTITYNUM_NONE)
    why = "not on the ground";
  else if (ps->weapon != WP_ROCKET_LAUNCHER && ps->weapon != WP_PLASMAGUN && ps->weapon != WP_BFG)
    why = "the weapon held has to be the rocket launcher, the plasma gun or the BFG";
  else if (ps->weaponTime > 0)
    why = "the weapon isn't ready";
  else if (ps->weaponstate != WEAPON_READY && ps->weaponstate != WEAPON_FIRING)
    why = "the weapon is being switched";
  if (why && say) tell(vaf("^3[jsob] nothing done: %s\n", why));
  return why == NULL;
}

// Where the player will be at the start of each upcoming pmove slot if he just keeps doing what he is doing
// on the ground: [0] = now. The jump can only go out a few frames from now (the view has to be turned, and
// a usercmd has to line up with the shot's slot), and a player who is still sliding to a stop or running is
// somewhere else by then - a plan made for where he is now would be stale.
#define RJ_GROUND 24
static state_t ground[RJ_GROUND];
static int32_t num_ground;

static void extrapolate_ground(playerState_t const* ps)
{
  state_t s;
  VectorCopy(ps->origin, s.origin);
  VectorCopy(ps->velocity, s.velocity);
  // walk_step reads the keys, the view and the box from w
  w.ps = *ps;
  trap_GetUserCmd(trap_GetCurrentCmdNumber(), &w.cmd);
  VectorSet(w.maxs, 15, 15, (ps->pm_flags & PMF_DUCKED) ? 16 : 32);
  num_ground = 0;
  for (int32_t i = 0; i < RJ_GROUND; ++i)
  {
    ground[num_ground++] = s;
    if (!walk_step(&s)) break;
  }
}

static qboolean is_moving(playerState_t const* ps)
{
  if (ps->velocity[0] || ps->velocity[1]) return qtrue;
  usercmd_t c;
  return trap_GetUserCmd(trap_GetCurrentCmdNumber(), &c) && (c.forwardmove || c.rightmove);
}

// Search every jump slot from `min_frames` frames ahead on: the state the player will be in there, the delays
// that line up from there, and (up to max_nudge) the view. *slot receives the slot to jump in.
static candidate_t plan_search(
  playerState_t const* ps,
  int32_t              max_nudge,
  int32_t              min_frames,
  int32_t              hold,
  int32_t*             slot,
  candidate_t*         plain,
  int32_t*             plain_slot)
{
  candidate_t best;
  memset(&best, 0, sizeof(best));
  memset(plain, 0, sizeof(*plain));
  *slot       = 0;
  *plain_slot = 0;

  qboolean const fixed = cvar_getInteger("pmove_fixed") != 0;
  predict_cmd_times();
  extrapolate_ground(ps);
  int32_t const  now_slot = slot_of(latest_cmd_time());
  qboolean const moving   = is_moving(ps);

  for (int32_t f = min_frames; f < min_frames + RJ_MAX_WAIT; ++f)
  {
    int32_t const before = slot_of(f ? pred_times[f - 1] : latest_cmd_time());
    if (fixed && slot_of(pred_times[f]) <= before) continue; // that usercmd will be dropped
    int32_t const steps = fixed ? (before - now_slot) / RJ_CMD_MSEC : f;
    if (steps < 0 || steps >= num_ground) break; // can't tell where the player will be by then

    uint32_t mask = 0;
    for (int32_t d = 1; d <= RJ_MAX_DELAY; ++d)
      if (!fixed || lines_up(f, d)) mask |= 1u << d;
    if (!mask) continue;

    capture_state(ps, &ground[steps], hold);
    w.reachable = mask;
    candidate_t p;
    // a yaw that changes while the player walks would change where he walks: only the pitch then
    candidate_t const c = search(max_nudge, !moving, &p);
    if (better(&c, &best))
    {
      best  = c;
      *slot = fixed ? before + RJ_CMD_MSEC : 0;
    }
    if (p.valid && (!plain->valid || p.apex > plain->apex + .01f))
    {
      *plain      = p;
      *plain_slot = fixed ? before + RJ_CMD_MSEC : 0;
    }
    // standing still every slot is the same: the first one that offers an overbounce is as good as any
    if (!moving && best.valid && best.certain) break;
  }
  return best;
}

//
// the floor meant, and the aim that reaches it
//

static void find_target(playerState_t const* ps)
{
  vec3_t  eye, forward, end;
  trace_t tr;
  VectorCopy(ps->origin, eye);
  eye[2] += (float)ps->viewheight;
  AngleVectors(ps->viewangles, forward, NULL, NULL);
  VectorMA(eye, 16384, forward, end);
  trap_CM_BoxTrace(&tr, eye, end, NULL, NULL, 0, MASK_PLAYERSOLID);

  aimed.other   = qfalse;
  aimed.stand_z = ps->origin[2];
  VectorCopy(ps->origin, aimed.point);
  aimed.point[2] += player_mins[2];
  if (tr.fraction == 1.f || tr.plane.normal[2] < .999f)
  {
    out("^3[jsob] the crosshair isn't on a flat floor: taking the floor you stand on\n");
    return;
  }

  // origin of a player standing where the crosshair is: a point trace ends 0.125 above the floor and so does
  // a box, whose origin is 24 above its bottom; a box dropped there says it exactly, where one fits
  VectorCopy(tr.endpos, aimed.point);
  float stand = tr.endpos[2] - player_mins[2];
  {
    vec3_t const maxs = { 15, 15, (ps->pm_flags & PMF_DUCKED) ? 16 : 32 };
    vec3_t       from, to;
    trace_t      box;
    VectorCopy(tr.endpos, from);
    VectorCopy(tr.endpos, to);
    from[2] += 40;
    to[2] -= 8;
    trap_CM_BoxTrace(&box, from, to, player_mins, maxs, 0, MASK_PLAYERSOLID);
    if (!box.startsolid && box.fraction < 1.f && box.plane.normal[2] > .999f) stand = box.endpos[2];
  }
  aimed.stand_z = stand;
  aimed.other   = fabsf(stand - ps->origin[2]) > 1.f;
}

// The view the search starts from, as angle units to turn by. Returns qfalse when no shot lands on the floor
// meant.
static qboolean coarse_aim(playerState_t const* ps, int32_t hold, int32_t* turn_pitch, int32_t* turn_yaw)
{
  float const   to_units = 65536.f / 360.f;
  float const   down     = RJ_PITCH_LIMIT - RJ_AIM_MARGIN;
  int32_t const straight = (int32_t)((down - ps->viewangles[PITCH]) * to_units);
  *turn_pitch            = straight;
  *turn_yaw              = 0;
  if (!aimed.other) return qtrue; // the highest jump is straight down

  // where the jump will start, near enough: a few slots on
  extrapolate_ground(ps);
  capture_state(ps, &ground[num_ground > 3 ? 3 : num_ground - 1], hold);
  w.reachable = ~0u;

  // looking away from the target, so that the blast in front of the player pushes him toward it
  float const   away      = RAD2DEG(atan2f(ps->origin[1] - aimed.point[1], ps->origin[0] - aimed.point[0]));
  int32_t const away_turn = (int16_t)(int32_t)((away - ps->viewangles[YAW]) * to_units);
  int32_t const yaws[2]   = { 0, away_turn };
  int32_t const delay     = delay_max() < 2 ? 1 : 2;

  for (int32_t y = 0; y < 2; ++y)
  {
    candidate_t best;
    memset(&best, 0, sizeof(best));
    // coarse first, then once more around the best at a quarter of the step
    float from = down, to = RJ_COARSE_MIN, step = RJ_COARSE_STEP;
    for (int32_t pass = 0; pass < 2; ++pass)
    {
      for (float pitch = from; pitch >= to; pitch -= step)
      {
        if (pitch > down) continue;
        int32_t const     nudge = (int32_t)((pitch - ps->viewangles[PITCH]) * to_units);
        candidate_t const c     = evaluate(delay, nudge, yaws[y], qtrue);
        if (!c.valid || (c.landing != LAND_NORMAL && c.landing != LAND_OVERBOUNCE) || !on_target(c.land[2])) continue;
        if (!best.valid || c.land_speed > best.land_speed) best = c;
      }
      if (!best.valid) break;
      float const centre = ps->viewangles[PITCH] + (float)best.nudge / to_units;
      from               = centre + RJ_COARSE_STEP;
      to                 = centre - RJ_COARSE_STEP;
      step               = RJ_COARSE_STEP * .25f;
    }
    if (best.valid)
    {
      *turn_pitch = best.nudge;
      *turn_yaw   = best.nudge_yaw;
      if (rj_debug.integer) describe(y ? "aim, looking away from the floor meant" : "aim, yaw left alone", &best);
      return qtrue;
    }
  }
  return qfalse;
}

// The key went down: fix the floor meant and turn the view to the aim. The search follows once the view is there
// (plan_from_view), from the state the player is in by then.
static void start(playerState_t const* ps)
{
  log_begin();
  if (cvar_getInteger("com_maxfps") != 125)
    tell(vaf(
      "^3[jsob] ^1com_maxfps is %i^3: with anything but 125 the server sometimes runs two of your usercmds before the "
      "missile explodes, and the blast then comes one usercmd late\n",
      cvar_getInteger("com_maxfps")));
  plan_jump_hold     = roll_jump_hold();
  int32_t const hold = plan_jump_hold;
  log_write(vaf(
    "\n==== use at cg.time %i, map %s ====\n  origin %.3f %.3f %.3f  velocity %.2f %.2f %.2f  view %.4f %.4f  delta_angles %i %i\n"
    "  weapon %i weaponTime %i ground %i gravity %i speed %i pm_flags %i  jump hold %i cmds\n"
    "  cvars: nudge %s delay_max %i explode_offset %i  pmove_fixed %i pmove_msec %i g_synchronousClients %i sv_fps %i "
    "com_maxfps %i\n",
    cg.time,
    info_value(CG_ConfigString(0), "mapname"),
    ps->origin[0],
    ps->origin[1],
    ps->origin[2],
    ps->velocity[0],
    ps->velocity[1],
    ps->velocity[2],
    ps->viewangles[PITCH],
    ps->viewangles[YAW],
    ps->delta_angles[PITCH],
    ps->delta_angles[YAW],
    ps->weapon,
    ps->weaponTime,
    ps->groundEntityNum,
    ps->gravity,
    ps->speed,
    ps->pm_flags,
    hold,
    rj_nudge.string,
    delay_max(),
    rj_explode_offset.integer,
    cvar_getInteger("pmove_fixed"),
    cvar_getInteger("pmove_msec"),
    cvar_getInteger("g_synchronousClients"),
    cvar_getInteger("sv_fps"),
    cvar_getInteger("com_maxfps")));

  home_yaw = ps->viewangles[YAW];
  find_target(ps);
  log_write(vaf(
    "  floor meant: %s, crosshair at %.1f %.1f %.1f, standing height %.3f (own %.3f)\n",
    aimed.other ? "another one" : "the one stood on",
    aimed.point[0],
    aimed.point[1],
    aimed.point[2],
    aimed.stand_z,
    ps->origin[2]));

  int32_t turn_pitch, turn_yaw;
  if (!coarse_aim(ps, hold, &turn_pitch, &turn_yaw))
  {
    tell("^3[jsob] nothing done: no jump with this weapon lands on the floor under the crosshair from here\n");
    return;
  }
  out(vaf(
    "^3[jsob] aim for %s: turning the view by pitch %+.2f yaw %+.2f deg\n",
    aimed.other ? "the floor under the crosshair" : "the floor you stand on",
    (float)turn_pitch * (360.f / 65536.f),
    (float)turn_yaw * (360.f / 65536.f)));
  turn_view(turn_pitch, turn_yaw);
  state      = RJ_AIMING;
  state_time = cg.time;
}

// The view is at the aim: search around it for the overbounce and arm the jump. Returns qfalse if there is no
// jump to do at all.
static qboolean plan_from_view(playerState_t const* ps)
{
  int32_t const max_nudge = (int32_t)(rj_nudge.value * (65536.f / 360.f));
  int32_t const hold      = plan_jump_hold;

  // a nudged view needs a frame to reach the usercmds and one more to be read back
  int32_t const t0 = trap_Milliseconds();
  int32_t       slot, plain_slot;
  candidate_t   plain;
  candidate_t   best =
    plan_search(ps, max_nudge > 0 ? max_nudge : 0, max_nudge > 0 ? 3 : 1, hold, &slot, &plain, &plain_slot);
  int32_t const t1 = trap_Milliseconds();

  if (rj_debug.integer)
  {
    out(vaf(
      "^3[jsob] planned in %i ms: %i walk slots foreseen, usercmd step period %i (pmove_fixed %i, g_synchronousClients %i, "
      "velocity %.0f %.0f, holding %i %i)\n",
      t1 - t0,
      num_ground - 1,
      pred_period,
      cvar_getInteger("pmove_fixed"),
      cvar_getInteger("g_synchronousClients"),
      ps->velocity[0],
      ps->velocity[1],
      w.cmd.forwardmove,
      w.cmd.rightmove));
    if (plain.valid) describe("best plain jump at this view", &plain);
  }

  if (!best.valid)
  {
    if (!plain.valid)
    {
      tell("^3[jsob] nothing done: the shot wouldn't land within its blast radius of you\n");
      return qfalse;
    }
    out(vaf(
      "^3[jsob] no overbounce reachable from here (delays 1..%i, view +-%.2f deg): doing the best plain jump\n",
      delay_max(),
      rj_nudge.value));
    best = plain;
    slot = plain_slot;
  }
  else if (rj_debug.integer)
  {
    describe("chosen", &best);
    if (plain.valid) out(vaf("^3[jsob] apex against the plain jump at the aim: %+.1f\n", best.apex - plain.apex));
  }

  wanted_pitch = ps->viewangles[PITCH] + (float)best.nudge * (360.f / 65536.f);
  wanted_yaw   = AngleNormalize180(ps->viewangles[YAW] + (float)best.nudge_yaw * (360.f / 65536.f));
  plan         = best;
  plan_slot    = slot;
  log_write(vaf("  jump planned for slot %i (latest usercmd slot %i)\n", slot, slot_of(latest_cmd_time())));
  fine[PITCH] += best.nudge;
  fine[YAW] += best.nudge_yaw;
  turn_view(best.nudge, best.nudge_yaw);
  state      = RJ_ARMED;
  state_time = cg.time;
  return qtrue;
}

// Usercmd index (jump = 0) of a server command time.
static int32_t index_of(int32_t command_time)
{
  int32_t const d = slot_of(command_time) - plan_jump_time;
  if (d < -RJ_CMD_MSEC / 2) return -1; // before the jump (integer division would fold this onto 0)
  return (d + RJ_CMD_MSEC / 2) / RJ_CMD_MSEC;
}

// The slot in which the first usercmd after `from` carrying the jump (or the attack button) takes effect; 0 if
// there is none yet. A usercmd that isn't dropped runs every slot after the previous one up to its own: a
// jump happens in the first of them, a shot leaves from the position after the last.
static int32_t find_cmd_slot(int32_t from, qboolean attack)
{
  int32_t const latest = trap_GetCurrentCmdNumber();
  usercmd_t     prev;
  if (!trap_GetUserCmd(from, &prev)) return 0;
  for (int32_t n = from + 1; n <= latest; ++n)
  {
    usercmd_t c;
    if (!trap_GetUserCmd(n, &c)) return 0;
    qboolean const set     = attack ? (c.buttons & BUTTON_ATTACK) != 0 : c.upmove > 0;
    qboolean const dropped = slot_of(c.serverTime) <= slot_of(prev.serverTime);
    if (set && !dropped)
    {
      if (!cvar_getInteger("pmove_fixed")) return c.serverTime;
      return attack ? slot_of(c.serverTime) : slot_of(prev.serverTime) + RJ_CMD_MSEC;
    }
    if (!dropped) prev = c;
  }
  return 0;
}

// Every frame of a run: log each new usercmd and each new server playerstate next to the prediction, and
// notice the first usercmd at which the two part ways or the player's own input changes.
static void track(void)
{
  if (!rj_debug.integer) return;

  int32_t const latest = trap_GetCurrentCmdNumber();
  for (int32_t n = track_cmd + 1; n <= latest; ++n)
  {
    usercmd_t c;
    if (!trap_GetUserCmd(n, &c)) continue;
    log_write(vaf(
      "  cmd %i time %i slot %i move %i %i %i buttons %i angles %i %i\n",
      n,
      c.serverTime,
      slot_of(c.serverTime),
      c.forwardmove,
      c.rightmove,
      c.upmove,
      c.buttons,
      c.angles[PITCH],
      c.angles[YAW]));
    if (n <= plan_go_cmd) continue;
    if (!track_have_ref)
    {
      track_ref      = c;
      track_have_ref = qtrue;
      continue;
    }
    // the view matters until the shot is out, the movement keys for the whole flight
    qboolean const before_shot = !plan_fire_time || slot_of(c.serverTime) <= plan_fire_time;
    if (
      !view_changed && before_shot &&
      (c.angles[PITCH] != track_ref.angles[PITCH] || c.angles[YAW] != track_ref.angles[YAW]))
    {
      view_changed = qtrue;
      out(vaf(
        "^3[jsob] ^1the view moved between the jump and the shot^3: pitch %+.3f yaw %+.3f deg\n",
        (float)(int16_t)(c.angles[PITCH] - track_ref.angles[PITCH]) * (360.f / 65536.f),
        (float)(int16_t)(c.angles[YAW] - track_ref.angles[YAW]) * (360.f / 65536.f)));
    }
    if (!keys_changed && (c.forwardmove != w.cmd.forwardmove || c.rightmove != w.cmd.rightmove))
    {
      keys_changed = qtrue;
      out(vaf(
        "^3[jsob] ^1movement keys changed during the jump^3: now %i %i, planned with %i %i\n",
        c.forwardmove,
        c.rightmove,
        w.cmd.forwardmove,
        w.cmd.rightmove));
    }
  }
  track_cmd = latest;

  if (!plan_jump_time) return;
  playerState_t const* const sp = &getSnap()->ps;
  if (sp->commandTime == track_snap_time) return;
  track_snap_time   = sp->commandTime;
  int32_t const idx = index_of(sp->commandTime);
  if (idx < 0 || idx >= plan_num_states)
  {
    log_write(vaf(
      "  snap time %i cmd %i: server origin %.3f %.3f %.3f vel %.2f %.2f %.2f ground %i (no prediction)\n",
      sp->commandTime,
      idx,
      sp->origin[0],
      sp->origin[1],
      sp->origin[2],
      sp->velocity[0],
      sp->velocity[1],
      sp->velocity[2],
      sp->groundEntityNum));
    return;
  }
  state_t const* const p    = &plan_states[idx];
  float const          dorg = Distance(p->origin, sp->origin);
  log_write(vaf(
    "  snap time %i cmd %i: server origin %.3f %.3f %.3f vel %.2f %.2f %.2f ground %i | predicted origin %.3f %.3f %.3f "
    "vel %.2f %.2f %.2f | off by %.4f\n",
    sp->commandTime,
    idx,
    sp->origin[0],
    sp->origin[1],
    sp->origin[2],
    sp->velocity[0],
    sp->velocity[1],
    sp->velocity[2],
    sp->groundEntityNum,
    p->origin[0],
    p->origin[1],
    p->origin[2],
    p->velocity[0],
    p->velocity[1],
    p->velocity[2],
    dorg));
  if (diverged_at < 0 && dorg > .02f && idx < plan.land_cmd)
  {
    diverged_at = idx;
    out(vaf(
      "^3[jsob] ^1left the predicted path at cmd %i^3 (%s the blast): predicted origin %.3f %.3f %.3f vel %.1f %.1f %.1f, server "
      "origin %.3f %.3f %.3f vel %.1f %.1f %.1f\n",
      idx,
      idx <= plan.explode_cmd ? "before" : "after",
      p->origin[0],
      p->origin[1],
      p->origin[2],
      p->velocity[0],
      p->velocity[1],
      p->velocity[2],
      sp->origin[0],
      sp->origin[1],
      sp->origin[2],
      sp->velocity[0],
      sp->velocity[1],
      sp->velocity[2]));
  }
}

static void report(void)
{
  if (!plan_jump_time) return;

  if (!plan_fire_time)
  {
    plan_fire_time = find_cmd_slot(plan_go_cmd, qtrue);
    if (plan_fire_time && rj_debug.integer)
    {
      int32_t const d = (plan_fire_time - plan_jump_time) / RJ_CMD_MSEC;
      out(vaf(
        "^3[jsob] shot went out %i pmoves after the jump (planned %i)%s\n",
        d,
        plan.delay,
        d == plan.delay ? "" : "  ^1TIMING OFF"));
    }
    if (plan_fire_time && (plan_fire_time - plan_jump_time) / RJ_CMD_MSEC != plan.delay) timing_off = qtrue;
  }

  // undo the nudge once the shot is out
  if (!restore_done && plan_fire_time && frame_counter - plan_jump_frame > plan.delay + 3)
  {
    turn_home();
    restore_done = qtrue;
  }

  if (!rj_debug.integer) return;

  // the server's own word: the latest snapshot's playerstate, at its commandTime
  playerState_t const* const sp  = &getSnap()->ps;
  int32_t const              idx = index_of(sp->commandTime);
  if (idx < 0 || idx >= plan_num_states) return;
  state_t const* const p = &plan_states[idx];

  if (
    !reported_fire && idx <= plan.explode_cmd && idx < plan_num_pre &&
    sp->velocity[2] < plan_pre[idx].velocity[2] + 100)
  {
    reported_fire = qtrue;
    out(vaf(
      "^3[jsob] before the blast, cmd %i: predicted origin %.3f %.3f %.3f vz %.1f, server origin %.3f %.3f %.3f vz %.1f%s\n",
      idx,
      p->origin[0],
      p->origin[1],
      p->origin[2],
      p->velocity[2],
      sp->origin[0],
      sp->origin[1],
      sp->origin[2],
      sp->velocity[2],
      Distance(p->origin, sp->origin) < .01f ? "  ^2MATCH" : "  ^1MISMATCH"));
  }

  // the first snapshot in which the velocity is far above the blast-free jump is the usercmd the blast followed
  if (!reported_blast && idx < plan_num_pre && sp->velocity[2] > plan_pre[idx].velocity[2] + 100)
  {
    reported_blast = qtrue;
    if (idx != plan.explode_cmd) timing_off = qtrue;
    vec3_t dv;
    VectorSubtract(sp->velocity, plan_pre[idx].velocity, dv);
    float const mag = VectorLength(dv);
    // undo G_Damage: dv = normalize(origin + (0 0 24) - blast) * 5 * points; the blast height is the one thing
    // taken from the plan
    float const t = dv[2] != 0 ? (sp->origin[2] + 24 - plan.blast[2]) / dv[2] : 0;
    out(vaf(
      "^3[jsob] blast seen after cmd %i (planned %i)%s: server origin %.3f %.3f %.3f, velocity change %.2f %.2f %.2f = "
      "%.1f pts (planned %i)\n",
      idx,
      plan.explode_cmd,
      idx == plan.explode_cmd ? "" : "  ^1TIMING OFF^3",
      sp->origin[0],
      sp->origin[1],
      sp->origin[2],
      dv[0],
      dv[1],
      dv[2],
      mag / RJ_KNOCKBACK_SCALE,
      plan.knockback));
    out(vaf(
      "^3[jsob] blast point: server %.2f %.2f %.0f (worked back from the velocity change), planned %.0f %.0f %.0f, with "
      "the muzzle from the exact origin %.0f %.0f %.0f\n",
      sp->origin[0] - dv[0] * t,
      sp->origin[1] - dv[1] * t,
      plan.blast[2],
      plan.blast[0],
      plan.blast[1],
      plan.blast[2],
      plan_blast_alt[0],
      plan_blast_alt[1],
      plan_blast_alt[2]));
    if (idx == plan.explode_cmd)
    {
      state_t after = plan_pre[idx];
      apply_blast(&after, plan.blast);
      if (Distance(after.velocity, sp->velocity) >= .05f) blast_mismatch = qtrue;
      out(vaf(
        "^3[jsob] velocity after the blast: predicted %.2f %.2f %.2f, server %.2f %.2f %.2f%s\n",
        after.velocity[0],
        after.velocity[1],
        after.velocity[2],
        sp->velocity[0],
        sp->velocity[1],
        sp->velocity[2],
        Distance(after.velocity, sp->velocity) < .05f ? "  ^2MATCH" : "  ^1MISMATCH"));
    }
  }
}

void init_rjob(void)
{
  init_cvars(rj_cvars, ARRAY_LEN(rj_cvars));
  register_button("mdd_jumpshoot_overbounce", &held);
  state = RJ_IDLE;
}

void run_rjob(void)
{
  update_cvars(rj_cvars, ARRAY_LEN(rj_cvars));
  ++frame_counter;
  if (!cg.demoPlayback && rj_debug.integer) ring_record();
  qboolean const turning = turn_update();

  if (cg.demoPlayback) return;
  playerState_t const* const ps = getPs();
  if (ps->clientNum != cg.clientNum || ps->pm_type != PM_NORMAL || (ps->pm_flags & PMF_FOLLOW))
  {
    was_held = held;
    return;
  }

  qboolean const pressed = held && !was_held;
  was_held               = held;

  switch (state)
  {
  case RJ_IDLE:
    if (pressed && view_is_home() && !turning)
    {
      attempts = 0;
      if (ready(ps, qtrue)) start(ps);
    }
    else if (view_is_home() && !turning)
    {
      restore_look_cvars();
      log_end(); // a use that ended without a jump (nothing done, aborted)
    }
    break;

  case RJ_AIMING:
    // the turn has to be in the usercmds, and the predicted state has to have been made from them
    if (turning || cg.time - state_time < 2 * input_dt()) break;
    if (!ready(ps, qtrue) || !plan_from_view(ps))
    {
      turn_home();
      state = RJ_IDLE;
    }
    break;

  case RJ_ARMED:
  {
    // The plan names a pmove slot to jump in. Wait for the frame whose usercmd starts with that slot, then
    // check the plan against where the player really is before sending anything.
    if (turning) break;
    qboolean const fixed = cvar_getInteger("pmove_fixed") != 0;
    int32_t const  first = slot_of(latest_cmd_time()) + RJ_CMD_MSEC; // first slot the next usercmd runs
    if (fixed && plan_slot && first < plan_slot && cg.time - state_time < 400) break;
    if (fixed && slot_of(cg.time) < first) break; // this frame's usercmd will be dropped: next frame

    if (!ready(ps, qtrue))
    {
      turn_home();
      state = RJ_IDLE;
      break;
    }

    capture(ps, plan_jump_hold);
    predict_cmd_times();
    if (plan.nudge || plan.nudge_yaw)
      out(vaf(
        "^3[jsob] view after the nudge: pitch %.4f yaw %.4f, wanted %.4f %.4f%s\n",
        ps->viewangles[PITCH],
        ps->viewangles[YAW],
        wanted_pitch,
        wanted_yaw,
        fabsf(ps->viewangles[PITCH] - wanted_pitch) < .003f &&
            fabsf(AngleNormalize180(ps->viewangles[YAW] - wanted_yaw)) < .003f
          ? ""
          : "  ^1OFF"));

    // delays that some usercmd will end on if the jump goes out now
    uint32_t mask = 0;
    for (int32_t d = 1; d <= RJ_MAX_DELAY; ++d)
      if (!fixed || lines_up(0, d)) mask |= 1u << d;
    w.reachable = mask ? mask : ~0u;

    qboolean const wanted_ob = plan.landing == LAND_OVERBOUNCE;
    candidate_t    c;
    memset(&c, 0, sizeof(c));
    if (w.reachable & (1u << plan.delay)) c = evaluate(plan.delay, 0, 0, qtrue);
    if (wanted_ob && !(c.valid && c.landing == LAND_OVERBOUNCE && on_target(c.land[2])))
    {
      // not where the plan expected (slot missed, view or movement changed): anything else from right here?
      candidate_t       p;
      candidate_t const alt = search(0, qfalse, &p);
      if (alt.valid)
      {
        out("^3[jsob] the plan no longer holds here, but another delay overbounces from this state\n");
        c = alt;
      }
      else if (++attempts < 3)
      {
        out(vaf(
          "^3[jsob] the plan no longer holds here (planned slot %i, next usercmd starts at %i): planning again\n",
          plan_slot,
          first));
        // keep the aim, take back what the search added to it, and search again from there
        turn_view(-fine[PITCH], -fine[YAW]);
        fine[PITCH] = fine[YAW] = 0;
        state                   = RJ_AIMING;
        state_time              = cg.time;
        break;
      }
      else
      {
        out("^3[jsob] no overbounce after 3 tries: doing the best plain jump\n");
        if (p.valid) c = p;
      }
    }
    if (!c.valid)
    {
      // a plain jump whose delay doesn't line up from here: take the best that does
      candidate_t p;
      search(0, qfalse, &p);
      c = p;
    }
    if (!c.valid)
    {
      tell("^3[jsob] nothing done: the shot wouldn't land within its blast radius of you\n");
      turn_home();
      state = RJ_IDLE;
      break;
    }
    c.nudge     = applied[PITCH];
    c.nudge_yaw = applied[YAW];
    set_plan(&c);
    if (rj_debug.integer) describe("going with", &c);

    begin_run();
    tap_key_at(K_MOVEUP, 0, (plan_jump_hold - 1) * input_dt() + 1);
    plan_go_cmd     = trap_GetCurrentCmdNumber();
    plan_jump_frame = frame_counter;
    log_write(vaf(
      "  jump sent at cg.time %i, usercmd step pattern period %i, delays that line up 0x%x\n",
      cg.time,
      pred_period,
      w.reachable));
    ring_dump(40, 60);
    state      = RJ_JUMPED;
    state_time = cg.time;
    break;
  }

  case RJ_JUMPED:
  {
    if (!plan_jump_time) plan_jump_time = find_cmd_slot(plan_go_cmd, qfalse);
    track();
    if (!plan_jump_time)
    {
      if (cg.time - state_time > 500)
      {
        // the jump never showed up in a usercmd (keys blocked, console open, ...): give up cleanly
        tell("^3[jsob] aborted: the jump was never sent\n");
        turn_home();
        state = RJ_IDLE;
      }
      break;
    }
    // The shot leaves from the position after the LAST pmove of its usercmd, so it goes out with the usercmd
    // that ends on slot jump + delay: the one made from this frame's input ends on slot_of(cg.time).
    int32_t const target = plan_jump_time + plan.delay * RJ_CMD_MSEC;
    qboolean      fire;
    if (cvar_getInteger("pmove_fixed"))
    {
      int32_t const last = slot_of(cg.time);
      fire               = last > slot_of(latest_cmd_time()) && last >= target; // not dropped, and it reaches the slot
      if (fire && last != target)
        out(vaf(
          "^3[jsob] ^1the planned slot was passed over^3: the shot ends %i slots after the jump, planned %i\n",
          (last - plan_jump_time) / RJ_CMD_MSEC,
          plan.delay));
    }
    else
    {
      fire = cg.time >= target - RJ_CMD_MSEC / 2;
    }
    if (fire)
    {
      tap_key(K_ATTACK);
      state = RJ_ACTIVE;
    }
    break;
  }

  case RJ_ACTIVE:
    track();
    report();
    if (plan_jump_time)
    {
      // landing: back on the ground after the blast
      // A landing shows as the fall ending: grounded, or the downward speed gone. An overbounce keeps the
      // speed (redirected along the ground or straight back up); a normal landing loses the vertical part.
      playerState_t const* const sp    = &getSnap()->ps;
      int32_t const              idx   = index_of(sp->commandTime);
      float const                speed = VectorLength(sp->velocity);
      static float               fall_speed, fall_vz;
      if (idx <= plan.explode_cmd + 4) fall_speed = fall_vz = 0;
      if (
        !reported_landing && idx > plan.explode_cmd + 4 && fall_vz < -RJ_OB_MIN_SPEED &&
        (sp->groundEntityNum != ENTITYNUM_NONE || sp->velocity[2] > fall_vz + 50))
      {
        reported_landing        = qtrue;
        qboolean const kept     = speed > .9f * fall_speed;
        qboolean const grounded = sp->groundEntityNum != ENTITYNUM_NONE && sp->velocity[2] < -RJ_OB_MIN_SPEED;
        if (rj_debug.integer)
          out(vaf(
            "^3[jsob] landed by cmd %i: fell at %.0f ups (vz %.0f), now %.0f ups (vz %.0f) -> %s (predicted %s at cmd %i)\n",
            idx,
            fall_speed,
            fall_vz,
            speed,
            sp->velocity[2],
            kept || grounded ? "^2OVERBOUNCE^3" : "no overbounce",
            plan.landing == LAND_OVERBOUNCE ? "overbounce" : "a normal landing",
            plan.land_cmd));
        // one line that says what happened and, if it failed, at which stage
        {
          qboolean const ob = kept || grounded;
          char           why[256];
          why[0] = 0;
          if (plan.landing != LAND_OVERBOUNCE) append(why, sizeof(why), " no overbounce was predicted (plain jump);");
          if (timing_off) append(why, sizeof(why), " shot or blast a usercmd off;");
          if (view_changed) append(why, sizeof(why), " view moved before the shot;");
          if (blast_mismatch) append(why, sizeof(why), " blast velocity differed from the prediction;");
          if (keys_changed) append(why, sizeof(why), " movement keys changed;");
          if (diverged_at >= 0) append(why, sizeof(why), vaf(" path left the prediction at cmd %i;", diverged_at));
          if (!why[0] && !ob)
            append(why, sizeof(why), " everything matched until the landing itself (landing model) - see jsob.log;");
          out(vaf("^3[jsob] RESULT: %s%s%s\n", ob ? "^2OVERBOUNCE^3" : "^1no overbounce^3", why[0] ? " -" : "", why));
        }
      }
      else if (sp->groundEntityNum == ENTITYNUM_NONE && sp->velocity[2] < 0)
      {
        fall_speed = speed;
        fall_vz    = sp->velocity[2];
      }
    }
    if ((reported_landing || cg.time - state_time > 20000) && restore_done && view_is_home())
    {
      restore_look_cvars();
      if (!reported_landing) out("^3[jsob] RESULT: ^1no landing seen within 20 s^3\n");
      log_end();
      state    = RJ_IDLE;
      attempts = 0;
    }
    else if (cg.time - state_time > 20000)
    {
      turn_home();
      restore_done = qtrue;
    }
    break;
  }
}
