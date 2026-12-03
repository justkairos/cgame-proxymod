/*
  ==============================
  +mdd_overbounce_jump: jump on the usercmd right after an overbounce converted your fall speed.

  How an overbounce happens (bg_pmove.c):
    cmd1 PM_AirMove ends with the player inside the 0.25u gap above the floor without the slide trace
         touching it. The trailing PM_GroundTrace marks the player grounded but never clips velocity,
         so velocity[2] is still the full fall speed (minus one frame of gravity).      -> "pending"
    cmd2 PM_WalkMove: PM_CheckJump (a jump here kills the OB), friction, accelerate, then
         vel = VectorLength(v); PM_ClipVelocity(v, groundnormal); VectorNormalize(v); VectorScale(v, vel)
         i.e. the fall speed is kept but redirected along the floor.                      -> "OB speed"
    cmd3 jump with the OB speed.

  We detect "pending" from the predicted player state (grounded, a negative z velocity that still
  decreased by gravity since last frame - a normal or slope landing always raises it), wait until the
  velocity changes (cmd2 ran) and tap jump so it lands in cmd3.

  +mdd_overbounce_shoot fires the weapon at that moment instead of jumping, +mdd_overbounce_jumpshoot jumps
  and fires once the jump has been seen (the shot is never in the usercmd of the jump).
  ==============================
*/
#include "cg_overbounce.h"

#include "bg_local.h"
#include "bg_pmove.h"
#include "cg_cvar.h"
#include "cg_input.h"
#include "cg_local.h"
#include "cg_utils.h"
#include "sys_files.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// A landing that arrives already converted is told from a normal landing by the speed it kept, and that takes
// an OB worth at least this much horizontal speed: running on the ground adds up to ~26 ups a frame as well.
#define OB_MIN_SEEN_GAIN   60.f
#define OB_PENDING_TIMEOUT 100 // ms; give up if the OB frame never shows up
#define OB_JUMP_TIMEOUT    200 // ms a jump press waits on the ground for its jump
// After an OB the clip leaves an upward z of 0.001 * V^2 / h (V fall speed, h horizontal speed). Above 10 ups
// PM_GroundTrace takes that as "jumping away" and the player hops: for 2 * vz / gravity seconds, so the faster
// the fall the longer. The jump key is pressed during the hop and held until the landing jumps.
#define OB_REGROUND_MARGIN 250  // ms on top of the computed hop time
#define OB_REGROUND_MAX    5000 // ms
#define OB_SHOT_MAX_WAIT   300  // ms the shot may wait for the weapon to come ready

// +mdd_overbounce_zwob: the forwardmove it asks for. Above this the air acceleration of one pmove
// (frametime * 320 / 127 * forwardmove) no longer rounds away and the player would drift during the fall.
#define ZWOB_MAX_STRENGTH 24

static vmCvar_t overbounce_debug;
static vmCvar_t overbounce_min_fall;
static vmCvar_t zwob_strength;
static vmCvar_t zero_fast;

static cvarTable_t overbounce_cvars[] = {
  { &overbounce_debug, "mdd_overbounce_debug", "0", CVAR_ARCHIVE_ND },
  { &overbounce_min_fall, "mdd_overbounce_min_fall", "20", CVAR_ARCHIVE_ND },
  { &zwob_strength, "mdd_overbounce_zwob_strength", "2", CVAR_ARCHIVE_ND },
  { &zero_fast, "mdd_overbounce_zero_fast", "1", CVAR_ARCHIVE_ND },
};

static qboolean held_overbounce_jump;
static qboolean held_overbounce_shoot;
static qboolean held_overbounce_jumpshoot;
static qboolean held_overbounce_zero;
static qboolean held_zwob;

static int32_t  prev_ground;
static float    prev_vz;
static float    prev_h;     // horizontal speed
static float    prev_speed; // total speed
static qboolean pending;
static float    pending_vz;
static int32_t  pending_time;
static qboolean await_ground; // OB speed obtained but hopping (see OB_REGROUND_MARGIN): jump on the landing
static int32_t  await_time;
static int32_t  await_timeout;
static qboolean shoot_on_jump; // +mdd_overbounce_jumpshoot: fire as soon as the jump that was pressed is seen
static int32_t  shoot_on_jump_until;

void init_overbounce(void)
{
  init_cvars(overbounce_cvars, ARRAY_LEN(overbounce_cvars));
  register_button("mdd_overbounce_jump", &held_overbounce_jump);
  register_button("mdd_overbounce_shoot", &held_overbounce_shoot);
  register_button("mdd_overbounce_jumpshoot", &held_overbounce_jumpshoot);
  register_button("mdd_overbounce_zero", &held_overbounce_zero);
  register_button("mdd_overbounce_zwob", &held_zwob);

  prev_ground   = ENTITYNUM_NONE;
  prev_vz       = 0;
  prev_h        = 0;
  prev_speed    = 0;
  pending       = qfalse;
  await_ground  = qfalse;
  shoot_on_jump = qfalse;
}

// one of the buttons that jump with the overbounce / that fire with it
static qboolean want_jump(void)
{
  return held_overbounce_jump || held_overbounce_jumpshoot;
}

static qboolean want_shoot(void)
{
  return held_overbounce_shoot || held_overbounce_jumpshoot;
}

qboolean overbounce_jump_held(void)
{
  return want_jump();
}

qboolean overbounce_jump_pending(void)
{
  return want_jump() && (pending || await_ground);
}

// Fire the held weapon, `delay` ms from now at the earliest and not before it is ready.
static void shoot(playerState_t const* ps, int32_t delay, char const* when)
{
  if (ps->weaponTime > OB_SHOT_MAX_WAIT)
  {
    if (overbounce_debug.integer)
      trap_Print(vaf("^3[overbounce] no shot %s: the weapon needs another %i ms\n", when, ps->weaponTime));
    return;
  }
  if (ps->weaponTime > delay) delay = ps->weaponTime;
  if (delay > 0)
    tap_key_at(K_ATTACK, delay, 0);
  else
    tap_key(K_ATTACK);
  if (overbounce_debug.integer)
    trap_Print(vaf("^3[overbounce] shot %s at %i, +attack in %i ms\n", when, cg.time, delay));
}

// The overbounce has happened (the velocity is converted): jump with it as soon as the engine allows, and / or
// fire, depending on the buttons held.
static void jump_with_ob(playerState_t const* ps, qboolean on_ground, char const* how)
{
  if (!want_jump())
  {
    if (want_shoot())
      shoot(ps, 0, "with the overbounce");
    else if (overbounce_debug.integer)
      trap_Print(vaf("^3[overbounce] OB at %i (%s), key not held\n", cg.time, how));
    return;
  }
  int32_t timeout = OB_JUMP_TIMEOUT;
  if (!on_ground)
  {
    // hopping: press now, the key is still down when the hop lands
    float const g   = ps->gravity > 0 ? (float)ps->gravity : 800.f;
    float const hop = ps->velocity[2] > 0 ? 2000.f * ps->velocity[2] / g : 0;
    timeout         = (int32_t)hop + OB_REGROUND_MARGIN;
    if (timeout > OB_REGROUND_MAX) timeout = OB_REGROUND_MAX;
    await_ground  = qtrue;
    await_time    = cg.time;
    await_timeout = timeout;
  }
  if (!key_is_held(K_MOVEUP) && jump_was_released())
  {
    tap_jump_latched(input_stagger(), timeout);
    if (want_shoot() && jump_latched())
    {
      shoot_on_jump       = qtrue;
      shoot_on_jump_until = cg.time + timeout;
    }
  }
  if (overbounce_debug.integer)
  {
    char where[64];
    if (on_ground)
      snprintf(where, sizeof(where), "on the ground");
    else
      snprintf(where, sizeof(where), "hopping, landing expected within %i ms", timeout);
    trap_Print(vaf(
      "^3[overbounce] OB at %i (%s): speed %.0f (%.0f %.0f %.0f), %s, jump key %s\n",
      cg.time,
      how,
      VectorLength(ps->velocity),
      ps->velocity[0],
      ps->velocity[1],
      ps->velocity[2],
      where,
      jump_latched() ? "pressed" : "NOT pressed (jump key already down)"));
  }
}

/*
=================
zero_choose

mdd_overbounce_zero_fast: pick the keys by trying them. One pmove of every key combination is computed the way
PM_AirMove does it (PM_CmdScale, PM_Accelerate, the velocity snap) and

  - far from 0 the combination that leaves the least speed is taken. On VQ3 that is whichever of the eight
    directions lies closest to straight against the velocity (2.56 ups a pmove at best, that is the engine's
    limit); on CPM it is very often a strafe key alone, which brakes at 16.8 ups a pmove where back / forward
    only manage 6.4;
  - close to 0 the shortest sequence of usercmds that ends on exactly (0, 0) is searched, over running, walking
    and ducking, and its first step is taken. With pmove_fixed a usercmd runs no, one or two pmoves, and which
    is known ahead (input_predict_pmoves): a step that is right for one pmove overshoots when two are run.

Every frame decides anew from the velocity it finds, so a model that is slightly off costs a frame, not the
result.
=================
*/
typedef struct
{
  int8_t   f, r; // -1, 0, 1: back / forward, left / right
  qboolean walk, duck;
} zero_option_t;

#define ZERO_NEAR   8  // speed below which the exact sequence is searched
#define ZERO_GRID   12 // velocities up to this, per axis, take part in that search
#define ZERO_DEPTH  10 // usercmds a sequence may take
#define ZERO_SIDE   (2 * ZERO_GRID + 1)
#define ZERO_STATES (ZERO_SIDE * ZERO_SIDE)

static zero_option_t const zero_options[] = {
  // running first: among sequences of equal length the one found first wins, and it should not duck or walk
  // without need
  { 1, 0, 0, 0 },  { -1, 0, 0, 0 },  { 0, 1, 0, 0 },  { 0, -1, 0, 0 },  { 1, 1, 0, 0 },  { 1, -1, 0, 0 },
  { -1, 1, 0, 0 }, { -1, -1, 0, 0 }, { 1, 0, 1, 0 },  { -1, 0, 1, 0 },  { 0, 1, 1, 0 },  { 0, -1, 1, 0 },
  { 1, 1, 1, 0 },  { 1, -1, 1, 0 },  { -1, 1, 1, 0 }, { -1, -1, 1, 0 }, { 1, 0, 0, 1 },  { -1, 0, 0, 1 },
  { 0, 1, 0, 1 },  { 0, -1, 0, 1 },  { 1, 1, 0, 1 },  { 1, -1, 0, 1 },  { -1, 1, 0, 1 }, { -1, -1, 0, 1 },
  { 1, 0, 1, 1 },  { -1, 0, 1, 1 },  { 0, 1, 1, 1 },  { 0, -1, 1, 1 },  { 1, 1, 1, 1 },  { 1, -1, 1, 1 },
  { -1, 1, 1, 1 }, { -1, -1, 1, 1 },
};
#define ZERO_OPTIONS     ((int32_t)ARRAY_LEN(zero_options))
#define ZERO_RUN_OPTIONS 8

// velocity after one airborne pmove with these keys
static void zero_step(
  playerState_t const* ps,
  vec2_t const         v,
  zero_option_t const* o,
  vec2_t const         forward,
  vec2_t const         right,
  qboolean             cpm,
  vec2_t               out)
{
  int32_t const move = o->walk ? 64 : 127;
  usercmd_t     cmd;
  memset(&cmd, 0, sizeof(cmd));
  cmd.forwardmove = (signed char)(o->f * move);
  cmd.rightmove   = (signed char)(o->r * move);
  cmd.upmove      = (signed char)(o->duck ? -move : 0);

  vec2_t wishdir = { forward[0] * cmd.forwardmove + right[0] * cmd.rightmove,
                     forward[1] * cmd.forwardmove + right[1] * cmd.rightmove };
  float  len     = VectorLength2(wishdir);
  out[0]         = v[0];
  out[1]         = v[1];
  if (len <= 0) return;
  wishdir[0] /= len;
  wishdir[1] /= len;
  float wishspeed = len * PM_CmdScale(ps, &cmd);

  float       accel   = pm_airaccelerate;
  float const current = v[0] * wishdir[0] + v[1] * wishdir[1];
  if (cpm)
  {
    if (!cmd.forwardmove)
    {
      // a strafe key alone: capped wishspeed, large acceleration
      if (wishspeed > cpm_airwishspeed) wishspeed = cpm_airwishspeed;
      accel = cpm_airstrafeaccelerate;
    }
    else if (current < 0)
    {
      accel = cpm_airstopaccelerate;
    }
  }

  float const addspeed = wishspeed - current;
  if (addspeed > 0)
  {
    float accelspeed = accel * pm_frametime * wishspeed;
    if (accelspeed > addspeed) accelspeed = addspeed;
    out[0] += accelspeed * wishdir[0];
    out[1] += accelspeed * wishdir[1];
  }
  out[0] = rintf(out[0]); // trap_SnapVector
  out[1] = rintf(out[1]);
}

// Where one pmove of every option takes every velocity near 0, for the view and physics it was built for:
// the search below then only looks things up. -1: out of the grid.
static int16_t  zero_table[ZERO_STATES][32];
static float    zero_table_yaw;
static int32_t  zero_table_speed;
static qboolean zero_table_cpm, zero_table_valid;

static void zero_build_table(playerState_t const* ps, vec2_t const forward, vec2_t const right, qboolean cpm)
{
  if (
    zero_table_valid && zero_table_yaw == ps->viewangles[YAW] && zero_table_speed == ps->speed && zero_table_cpm == cpm)
    return;
  for (int32_t state = 0; state < ZERO_STATES; ++state)
  {
    vec2_t const from = { (float)(state % ZERO_SIDE - ZERO_GRID), (float)(state / ZERO_SIDE - ZERO_GRID) };
    for (int32_t i = 0; i < ZERO_OPTIONS; ++i)
    {
      vec2_t to;
      zero_step(ps, from, &zero_options[i], forward, right, cpm, to);
      zero_table[state][i] = fabsf(to[0]) > ZERO_GRID || fabsf(to[1]) > ZERO_GRID
                               ? -1
                               : (int16_t)(((int32_t)to[1] + ZERO_GRID) * ZERO_SIDE + (int32_t)to[0] + ZERO_GRID);
    }
  }
  zero_table_yaw   = ps->viewangles[YAW];
  zero_table_speed = ps->speed;
  zero_table_cpm   = cpm;
  zero_table_valid = qtrue;
}

typedef enum
{
  ZERO_NONE, // nothing found that helps
  ZERO_KEEP, // whatever is held now is as good as anything: the next usercmd runs no pmove
  ZERO_SET,
} zero_choice_t;

static zero_choice_t zero_choose(
  playerState_t const* ps,
  vec2_t const         v,
  vec2_t const         forward,
  vec2_t const         right,
  qboolean             cpm,
  zero_option_t*       choice)
{
  float const speed = VectorLength2(v);

  // pmoves each upcoming usercmd will run, the one made from this frame's input first
  int32_t pmoves[ZERO_DEPTH];
  input_predict_pmoves(pmoves, ZERO_DEPTH);
  if (pmoves[0] == 0) return ZERO_KEEP;

  if (speed < ZERO_NEAR)
  {
    zero_build_table(ps, forward, right, cpm);

    // layer by layer over the usercmds: first[] is the option the way to a state started with
    static int8_t  first_a[ZERO_STATES], first_b[ZERO_STATES];
    static int16_t list_a[ZERO_STATES], list_b[ZERO_STATES];
    int8_t *       first = first_a, *first_next = first_b;
    int16_t *      list = list_a, *list_next = list_b;
    int32_t        count = 0;
    int32_t const  start = ((int32_t)rintf(v[1]) + ZERO_GRID) * ZERO_SIDE + (int32_t)rintf(v[0]) + ZERO_GRID;
    int32_t const  goal  = ZERO_GRID * ZERO_SIDE + ZERO_GRID;
    memset(first, -1, ZERO_STATES);
    first[start]  = 127; // no option yet
    list[count++] = (int16_t)start;

    for (int32_t depth = 0; depth < ZERO_DEPTH && count > 0; ++depth)
    {
      if (pmoves[depth] == 0) continue; // a usercmd that is dropped changes nothing
      int32_t count_next = 0;
      memset(first_next, -1, ZERO_STATES);
      for (int32_t n = 0; n < count; ++n)
      {
        int32_t const state = list[n];
        for (int32_t i = 0; i < ZERO_OPTIONS; ++i)
        {
          int32_t next = state;
          for (int32_t k = 0; k < pmoves[depth] && next >= 0; ++k) next = zero_table[next][i];
          if (next < 0 || first_next[next] != -1) continue;
          first_next[next] = first[state] == 127 ? (int8_t)i : first[state];
          if (next == goal)
          {
            *choice = zero_options[first_next[next]];
            return ZERO_SET;
          }
          list_next[count_next++] = (int16_t)next;
        }
      }
      int8_t* const  f = first;
      int16_t* const l = list;
      first            = first_next;
      first_next       = f;
      list             = list_next;
      list_next        = l;
      count            = count_next;
    }
    // no sequence within reach: fall through and at least get slower
  }

  // least speed after this usercmd; close to 0 walking and ducking may do better than running
  int32_t const count = speed < ZERO_NEAR ? ZERO_OPTIONS : ZERO_RUN_OPTIONS;
  float         best  = speed;
  qboolean      found = qfalse;
  for (int32_t i = 0; i < count; ++i)
  {
    vec2_t to = { v[0], v[1] };
    for (int32_t k = 0; k < pmoves[0]; ++k)
    {
      vec2_t const from = { to[0], to[1] };
      zero_step(ps, from, &zero_options[i], forward, right, cpm, to);
    }
    float const after = VectorLength2(to);
    if (after < best - .001f)
    {
      best    = after;
      *choice = zero_options[i];
      found   = qtrue;
    }
  }
  return found ? ZERO_SET : ZERO_NONE;
}

/*
=================
zero_horizontal

+mdd_overbounce_zero: kill horizontal velocity in the air with movement keys so the landing is a vertical OB.

A vertical OB needs the horizontal velocity to be exactly 0 at the OB frame: PM_Friction zeroes it when the
speed is < 1 and only then does the clip + rescale in PM_WalkMove send all of the fall speed straight up.
Velocities are snapped to integers after every pmove, so the last step must change a component of 1 by less
than 1.5 (so it rounds to 0) - air acceleration is 1 * frametime * wishspeed per frame, i.e. 2.56 running
(overshoots forever: 1 -> -2 -> 1 ...), 1.29 walking (1 -> -0.29 -> 0). CPM's airstop accel is 2.5x that,
so there the final approach additionally ducks (wishspeed * 0.25).
=================
*/
static qboolean zero_active; // we are holding movement keys for +mdd_overbounce_zero

static qboolean zwob_zeroing; // +mdd_overbounce_zwob wants the same thing first

static void zero_horizontal(playerState_t const* ps)
{
  if (!(held_overbounce_zero || zwob_zeroing) || ps->groundEntityNum != ENTITYNUM_NONE)
  {
    if (zero_active) release_move_keys();
    zero_active = qfalse;
    return;
  }
  zero_active = qtrue;

  vec2_t const v     = { ps->velocity[0], ps->velocity[1] };
  float const  speed = VectorLength2(v);
  if (speed < .5f)
  {
    release_move_keys(); // snapped to exactly (0, 0)
    return;
  }

  qboolean const cpm = (ps->pm_flags & PMF_PROMODE) != 0;

  // wish direction = against the velocity, expressed in the view frame (PM_AirMove projects to the flat plane)
  float const  yaw     = DEG2RAD(ps->viewangles[YAW]);
  vec2_t const forward = { cosf(yaw), sinf(yaw) };
  vec2_t const right   = { sinf(yaw), -cosf(yaw) };

  if (zero_fast.integer)
  {
    zero_option_t       o;
    zero_choice_t const c = zero_choose(ps, v, forward, right, cpm, &o);
    if (c == ZERO_KEEP) return;
    if (c == ZERO_SET)
    {
      set_key(K_FORWARD, o.f > 0);
      set_key(K_BACK, o.f < 0);
      set_key(K_MOVERIGHT, o.r > 0);
      set_key(K_MOVELEFT, o.r < 0);
      set_key(K_SPEED, o.walk == (cvar_getInteger("cl_run") != 0)); // CL_KeyMove: walking = !(in_speed ^ cl_run)
      set_key(K_MOVEDOWN, o.duck);
      return;
    }
    // nothing better than doing nothing was found: the careful rules below
  }
  float const df = -(v[0] * forward[0] + v[1] * forward[1]) / speed;
  float const dr = -(v[0] * right[0] + v[1] * right[1]) / speed;

  // 8-way quantization (sin 22.5 deg)
  qboolean f = df > .3827f, b = df < -.3827f, r = dr > .3827f, l = dr < -.3827f;

  // CPM: side keys alone get the 70-accel/30-wishspeed strafe treatment which overshoots near zero, so close in
  // prefer forward/back which use the (duckable, walkable) airstop acceleration
  if (cpm && speed < 20 && (f || b)) r = l = qfalse;

  set_key(K_FORWARD, f);
  set_key(K_BACK, b);
  set_key(K_MOVERIGHT, r);
  set_key(K_MOVELEFT, l);

  qboolean const want_walk = speed < (cpm ? 10.f : 4.f);
  set_key(K_SPEED, want_walk == (cvar_getInteger("cl_run") != 0)); // CL_KeyMove: walking = !(in_speed ^ cl_run)
  set_key(K_MOVEDOWN, cpm && speed < 10.f);
}

/*
=================
zwob

+mdd_overbounce_zwob: a diagonal overbounce out of a fall with no horizontal speed.

In the usercmd that converts an overbounce (PM_WalkMove) friction first zeroes a horizontal speed below 1, then
PM_Accelerate adds accel * frametime * wishspeed along the view direction, and the clip leaves 0.001 * V of z
(V the fall speed). Normalising and scaling that back to V launches the player at V along
  (h, 0.001 * V),   h = accel * frametime * speed / 127 * forwardmove  (0.2016 per unit on VQ3, 0.3024 on CPM)
so the smaller the forwardmove of that one usercmd, the steeper the launch; 0 is the vertical overbounce.

Keys can't make a forwardmove that small: a key held for 1 ms of an 8 ms frame is already 8 walking. The mouse
can: with +strafe down the engine adds -m_forward * (mouse dy * sensitivity) to forwardmove (CL_MouseMove).
A cgame can't move the mouse through the engine, so this moves the real one (sys_mouse_move), by the same
number of counts every frame of the fall. In the air such a forwardmove accelerates by less than half a unit
per pmove, which the velocity snap rounds away, so the player stays at 0 until the overbounce uses it.
=================
*/
static qboolean zwob_done;   // launched or landed: nothing more until the key is released
static qboolean zwob_fell;   // seen falling while the key was held
static qboolean zwob_mouse;  // we hold +strafe and move the mouse
static qboolean zwob_warned; // complained about the setup already during this press
static int32_t  zwob_counts; // mouse counts sent per frame, signed
static int32_t  zwob_expect; // forwardmove those should give

static void zwob_stop(void)
{
  if (zwob_mouse) set_key(K_STRAFE, qfalse);
  zwob_mouse   = qfalse;
  zwob_zeroing = qfalse;
}

// forwardmove CL_MouseMove makes of `counts` of mouse dy with +strafe down (same operations, in float)
static int32_t zwob_forwardmove(int32_t counts, float sens, float scale, float m_forward)
{
  float my = (float)counts;
  my *= sens;
  my *= scale;
  float const move = 0.f - m_forward * my;
  if (move > 127.f) return 127;
  if (move < -127.f) return -127;
  return (int32_t)move;
}

static void zwob_report_cmds(char const* what, playerState_t const* ps)
{
  if (!overbounce_debug.integer) return;
  char          cmds[128] = "";
  int32_t const latest    = trap_GetCurrentCmdNumber();
  for (int32_t i = 5; i >= 0; --i)
  {
    usercmd_t c;
    if (!trap_GetUserCmd(latest - i, &c)) continue;
    size_t const n = strlen(cmds);
    snprintf(cmds + n, sizeof(cmds) - n, " %i/%i", c.forwardmove, c.rightmove);
  }
  float const h = VectorLength2(ps->velocity);
  trap_Print(vaf(
    "^3[zwob] %s at %i: speed %.0f (horizontal %.0f, up %.0f, %.0f deg); last usercmds forward/right:%s (wanted %i/0)\n",
    what,
    cg.time,
    VectorLength(ps->velocity),
    h,
    ps->velocity[2],
    RAD2DEG(atan2f(ps->velocity[2], h)),
    cmds,
    zwob_expect));
}

static void zwob(playerState_t const* ps, qboolean on_ground, qboolean inactive)
{
  if (!held_zwob || inactive)
  {
    zwob_stop();
    zwob_done   = qfalse;
    zwob_fell   = qfalse;
    zwob_warned = qfalse;
    return;
  }
  if (zwob_done)
  {
    zwob_stop();
    return;
  }

  float const vz = ps->velocity[2];
  float const h  = VectorLength2(ps->velocity);

  if (!on_ground && vz < 0) zwob_fell = qtrue;

  if (zwob_fell && ((!on_ground && vz > 0) || (on_ground && vz >= 0)))
  {
    // going up again, or down on the ground with the fall speed gone: it is over either way
    zwob_report_cmds(h >= 1.f || vz > 0 ? "launched" : "landed without an overbounce", ps);
    zwob_done = qtrue;
    zwob_stop();
    return;
  }

  if (on_ground && !zwob_fell)
  {
    zwob_stop(); // standing around with the key down
    return;
  }

  if (h >= .5f)
  {
    // still moving sideways: get rid of that first, with the movement keys (zero_horizontal)
    if (zwob_mouse) set_key(K_STRAFE, qfalse);
    zwob_mouse   = qfalse;
    zwob_zeroing = !on_ground;
    return;
  }
  zwob_zeroing = qfalse;

  if (!zwob_mouse)
  {
    int32_t want = zwob_strength.integer;
    if (want < 1) want = 1;
    if (want > ZWOB_MAX_STRENGTH) want = ZWOB_MAX_STRENGTH;

    float const sens      = cvar_getValue("sensitivity");
    float const m_forward = cvar_getValue("m_forward");
    float const scale     = sensitivity_scale();
    // forward on the mouse is a negative dy; a negative m_forward or sensitivity turns that around
    int32_t const dir = m_forward * sens * scale < 0 ? 1 : -1;

    // the fewest counts that give the forwardmove asked for, or else the closest above 0
    zwob_counts = 0;
    zwob_expect = 0;
    for (int32_t n = 1; n <= 4096; ++n)
    {
      int32_t const f = zwob_forwardmove(dir * n, sens, scale, m_forward);
      if (f < 1) continue;
      if (!zwob_counts || abs(f - want) < abs(zwob_expect - want))
      {
        zwob_counts = dir * n;
        zwob_expect = f;
      }
      if (f >= want) break;
    }

    char const* problem = NULL;
    if (!zwob_counts)
      problem = "no mouse movement gives a forwardmove with this sensitivity and m_forward";
    else if (cvar_getValue("cl_mouseAccel") != 0.f)
      problem = "cl_mouseAccel is not 0, the forwardmove will be off";
    else if (cvar_getInteger("in_mouse") != 1)
      problem = "in_mouse is not 1 (raw input), the mouse movement may not arrive as sent";
    else if (zwob_expect != want)
      problem = "this sensitivity and m_forward can't make that strength exactly";
    if (problem && !zwob_warned)
    {
      zwob_warned = qtrue;
      trap_Print(vaf("^3[zwob] %s (strength %i, getting %i)\n", problem, want, zwob_expect));
    }
    if (!zwob_counts)
    {
      zwob_done = qtrue;
      zwob_stop();
      return;
    }
    if (overbounce_debug.integer)
      trap_Print(vaf(
        "^3[zwob] at %i: moving the mouse %i counts a frame for forwardmove %i (sensitivity %g, m_forward %g, "
        "zoom scale %g)\n",
        cg.time,
        zwob_counts,
        zwob_expect,
        sens,
        m_forward,
        scale));
  }

  release_move_keys();
  set_key(K_STRAFE, qtrue);
  zwob_mouse = qtrue;
  if (!sys_mouse_move(0, zwob_counts))
  {
    if (!zwob_warned) trap_Print("^3[zwob] can't move the mouse on this system\n");
    zwob_warned = qtrue;
    zwob_done   = qtrue;
    zwob_stop();
  }
}

void run_overbounce(void)
{
  update_cvars(overbounce_cvars, ARRAY_LEN(overbounce_cvars));

  playerState_t const* const ps        = getPs();
  qboolean const             on_ground = ps->groundEntityNum != ENTITYNUM_NONE;
  float const                vz        = ps->velocity[2];

  qboolean const inactive = cg.demoPlayback || ps->pm_type != PM_NORMAL || (ps->pm_flags & PMF_FOLLOW);

  zwob(ps, on_ground, inactive);

  if (inactive)
  {
    if (zero_active) release_move_keys();
    zero_active = qfalse;
  }
  else
  {
    zero_horizontal(ps);
  }

  float const h     = VectorLength2(ps->velocity);
  float const speed = VectorLength(ps->velocity);

  // z velocity must be below -this on the landing to count as an overbounce (mdd_overbounce_min_fall)
  float const min_fall = overbounce_min_fall.value > 1.f ? overbounce_min_fall.value : 1.f;
  // the horizontal speed an OB of the fall a frame ago would add
  float const ob_gain = prev_speed - prev_h;

  if (overbounce_debug.integer >= 2 && !inactive && on_ground && prev_ground == ENTITYNUM_NONE)
    trap_Print(vaf(
      "^5[overbounce] landing at %i: vz %.0f -> %.0f, horizontal %.0f -> %.0f, total %.0f -> %.0f\n",
      cg.time,
      prev_vz,
      vz,
      prev_h,
      h,
      prev_speed,
      speed));

  if (shoot_on_jump)
  {
    // PM_CheckJump sets PMF_JUMP_HELD in the pmove that jumps: the shot follows the jump, never shares its usercmd
    if (inactive || !want_shoot() || cg.time > shoot_on_jump_until)
    {
      shoot_on_jump = qfalse;
    }
    else if (!jump_was_released())
    {
      shoot_on_jump = qfalse;
      shoot(ps, 0, "after the jump");
    }
  }

  if (inactive)
  {
    pending      = qfalse;
    await_ground = qfalse;
  }
  else if (pending)
  {
    if (vz != pending_vz)
    {
      // cmd2 ran: velocity got converted
      pending = qfalse;
      jump_with_ob(ps, on_ground, "seen pending");
    }
    else if (cg.time - pending_time > OB_PENDING_TIMEOUT)
    {
      pending = qfalse;
    }
  }
  else if (await_ground)
  {
    // the key was pressed during the hop; this only tracks it for autojump and the debug output
    qboolean const jumped = !jump_was_released();
    if (jumped || !want_jump() || cg.time - await_time > await_timeout)
    {
      await_ground = qfalse;
      if (!jumped) release_jump();
      if (overbounce_debug.integer)
        trap_Print(vaf(
          "^3[overbounce] %s at %i, %i ms after the OB: speed %.0f\n",
          jumped ? "jumped" : "gave up waiting for the landing",
          cg.time,
          cg.time - await_time,
          speed));
    }
  }
  else if (on_ground && prev_ground == ENTITYNUM_NONE && vz < -min_fall && vz < prev_vz)
  {
    // landed inside the ground gap without the velocity being clipped: an overbounce is about to happen
    pending      = qtrue;
    pending_vz   = vz;
    pending_time = cg.time;
    if (overbounce_debug.integer)
      trap_Print(vaf("^3[overbounce] pending at %i: grounded with vz %.0f (prev %.0f)\n", cg.time, vz, prev_vz));
  }
  else if (
    prev_ground == ENTITYNUM_NONE && prev_vz < -min_fall && vz > .5f * prev_vz && ob_gain >= OB_MIN_SEEN_GAIN &&
    h > prev_h + .5f * ob_gain && fabsf(speed - prev_speed) < .1f * prev_speed + 50.f)
  {
    // The pending state was never visible: with pmove_fixed one usercmd in three runs two pmoves, and when
    // those are the landing and the conversion, the first thing we see is the result - airborne and falling
    // a frame ago, now the fall speed is gone and the same speed points along the floor: the horizontal speed
    // went from h to about sqrt(h^2 + vz^2). (A normal landing loses the fall speed, a knockback does not keep
    // the total.)
    jump_with_ob(ps, on_ground, "conversion already done");
  }

  prev_ground = ps->groundEntityNum;
  prev_vz     = vz;
  prev_h      = h;
  prev_speed  = speed;
}
