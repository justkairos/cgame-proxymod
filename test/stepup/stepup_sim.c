/*
  mdd_stepup_checker against a small world of solid boxes.

  player_trajectory.c is compiled into this file; the engine's traces are answered from axis-aligned boxes the
  way CM_TraceThroughBrush does (0.125 epsilon), everything else it asks for is a stub. A player is put in the
  air, flying at a ledge, and the checker's verdict is compared with what plain arithmetic says about the frame
  in which he reaches it: feet at or below the top by no more than a step and not rising - a step-up; further
  below, or rising - the wall; above - neither. Cases within two units of a boundary are left out, they are
  decided by details this arithmetic does not have.

  Also checked: where the mark is drawn (on the top edge, its length, centred on the player, cut off where the
  ledge ends), that mode 1 draws nothing for the wall and mode 2 does, in the other colour and pulsing, and that
  a wall with no top within reach is passed over.

  It shows that the checker reads the prediction correctly. It does not show that the prediction matches the
  game: that is the trajectory code's own business.

  Build (from the repository root, after a native cmake build so that version.h exists):
    gcc -O2 -fsanitize=address,undefined -Iinclude -I<build dir> test/stepup/stepup_sim.c src/bg_pmove.c \
        src/q_math.c src/q_shared.c -lm -o stepup_sim
*/
#include "../../src/player_trajectory.c"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

// ---------------------------------------------------------------------------------------------- world

typedef struct
{
  vec3_t mins, maxs;
} box_t;

static box_t   boxes[8];
static int32_t num_boxes;

static void add_box(float x0, float y0, float z0, float x1, float y1, float z1)
{
  box_t* const b = &boxes[num_boxes++];
  VectorSet(b->mins, x0, y0, z0);
  VectorSet(b->maxs, x1, y1, z1);
}

#define CLIP_EPSILON .125f

void trap_CM_BoxTrace(
  trace_t*     results,
  vec3_t const start,
  vec3_t const end,
  vec3_t const mins,
  vec3_t const maxs,
  clipHandle_t model,
  int32_t      mask)
{
  (void)model;
  (void)mask;
  static vec3_t const zero = { 0, 0, 0 };
  if (!mins) mins = zero;
  if (!maxs) maxs = zero;
  memset(results, 0, sizeof(*results));
  results->fraction = 1.f;
  for (int32_t b = 0; b < num_boxes; ++b)
  {
    float    enter = -1.f, leave = 1.f;
    qboolean getout = qfalse, startout = qfalse, miss = qfalse;
    vec3_t   normal = { 0, 0, 0 };
    for (int32_t side = 0; side < 6; ++side)
    {
      int32_t const axis = side / 2;
      float const   sign = side & 1 ? 1.f : -1.f;
      float const   dist = side & 1 ? boxes[b].maxs[axis] - mins[axis] : -(boxes[b].mins[axis] - maxs[axis]);
      float const   d1   = sign * start[axis] - dist;
      float const   d2   = sign * end[axis] - dist;
      if (d2 > 0) getout = qtrue;
      if (d1 > 0) startout = qtrue;
      if (d1 > 0 && (d2 >= CLIP_EPSILON || d2 >= d1))
      {
        miss = qtrue;
        break;
      }
      if (d1 <= 0 && d2 <= 0) continue;
      if (d1 > d2)
      {
        float f = (d1 - CLIP_EPSILON) / (d1 - d2);
        if (f < 0) f = 0;
        if (f > enter)
        {
          enter = f;
          VectorClear(normal);
          normal[axis] = sign;
        }
      }
      else
      {
        float f = (d1 + CLIP_EPSILON) / (d1 - d2);
        if (f > 1) f = 1;
        if (f < leave) leave = f;
      }
    }
    if (miss) continue;
    if (!startout)
    {
      results->startsolid = qtrue;
      if (!getout)
      {
        results->allsolid = qtrue;
        results->fraction = 0;
      }
      continue;
    }
    if (enter < leave && enter > -1 && enter < results->fraction)
    {
      if (enter < 0) enter = 0;
      results->fraction = enter;
      VectorCopy(normal, results->plane.normal);
    }
  }
  for (int32_t i = 0; i < 3; ++i) results->endpos[i] = start[i] + results->fraction * (end[i] - start[i]);
}

void trap_CM_TransformedBoxTrace(
  trace_t*     results,
  vec3_t const start,
  vec3_t const end,
  vec3_t const mins,
  vec3_t const maxs,
  clipHandle_t model,
  int32_t      mask,
  vec3_t const origin,
  vec3_t const angles)
{
  (void)start;
  (void)end;
  (void)mins;
  (void)maxs;
  (void)model;
  (void)mask;
  (void)origin;
  (void)angles;
  memset(results, 0, sizeof(*results));
  results->fraction = 1.f;
}
clipHandle_t trap_CM_InlineModel(int32_t index)
{
  (void)index;
  return 0;
}
int32_t trap_CM_PointContents(vec3_t const p, clipHandle_t model)
{
  (void)p;
  (void)model;
  return 0;
}

// ---------------------------------------------------------------------------------------------- engine

cg_t                 cg;
static playerState_t player;
static snapshot_t    snap;
static int32_t       clock_ms;
static refEntity_t   beam;
static int32_t       beams;

playerState_t const* getPs(void)
{
  return &player;
}
snapshot_t const* getSnap(void)
{
  return &snap;
}
void trap_SnapVector(float* v)
{
  for (int i = 0; i < 3; ++i) v[i] = rintf(v[i]);
}
void trap_Print(char const* t)
{
  (void)t;
}
int32_t trap_Milliseconds(void)
{
  return clock_ms;
}
int32_t trap_GetCurrentCmdNumber(void)
{
  return 1;
}
qboolean trap_GetUserCmd(int32_t n, usercmd_t* c)
{
  (void)n;
  memset(c, 0, sizeof(*c));
  return qtrue;
}
qhandle_t trap_R_RegisterShader(char const* name)
{
  (void)name;
  return 1;
}
void trap_R_AddRefEntityToScene(refEntity_t const* e)
{
  beam = *e;
  ++beams;
}
int32_t cvar_getInteger(char const* name)
{
  (void)name;
  return 0;
}
void init_help(help_t const* h, size_t n)
{
  (void)h;
  (void)n;
}
void update_cvars(cvarTable_t const* t, size_t n)
{
  (void)t;
  (void)n;
}
void init_cvars(cvarTable_t const* t, size_t n)
{
  for (size_t i = 0; i < n; ++i)
  {
    snprintf(t[i].vmCvar->string, sizeof(t[i].vmCvar->string), "%s", t[i].defaultString);
    t[i].vmCvar->value   = (float)atof(t[i].defaultString);
    t[i].vmCvar->integer = atoi(t[i].defaultString);
  }
}
char const* ParseVec(char const* data, vec_t* vec, uint8_t size)
{
  char* end = (char*)data;
  for (uint8_t i = 0; i < size; ++i) vec[i] = strtof(end, &end);
  return end;
}
void rgba_to_bytes(vec4_t const rgba, byte out[4])
{
  for (int c = 0; c < 3; ++c) out[c] = (byte)(rgba[c] * rgba[3] * 255 + .5f);
  out[3] = (byte)(rgba[3] * 255 + .5f);
}
void CG_DrawBoxAt(vec3_t origin, qboolean ducked, vec4_t rgba, qboolean full, qhandle_t shader)
{
  (void)origin;
  (void)ducked;
  (void)rgba;
  (void)full;
  (void)shader;
}

// ---------------------------------------------------------------------------------------------- checks

static int32_t checks, failed;

static void check(qboolean ok, char const* what, ...)
{
  ++checks;
  if (ok) return;
  ++failed;
  va_list ap;
  va_start(ap, what);
  printf("FAILED: ");
  vprintf(what, ap);
  printf("\n");
  va_end(ap);
}

static uint32_t rng = 4242;
static float    frand(float lo, float hi)
{
  rng = rng * 1664525u + 1013904223u;
  return lo + (hi - lo) * (float)((rng >> 8) & 0xffff) / 65535.f;
}

#define LEDGE_X 200.f

static void world(float top, float y0, float y1)
{
  num_boxes = 0;
  add_box(-8192, -8192, -64, 8192, 8192, 0); // the floor
  add_box(LEDGE_X, y0, 0, 8192, y1, top);    // the ledge, its face at x = LEDGE_X
}

static void put_player(float x, float y, float z, float vx, float vz)
{
  memset(&player, 0, sizeof(player));
  VectorSet(player.origin, x, y, z);
  VectorSet(player.velocity, vx, 0, vz);
  player.groundEntityNum = ENTITYNUM_NONE;
  player.pm_type         = PM_NORMAL;
  player.gravity         = 800;
  player.speed           = 320;
  player.viewheight      = 26;
  player.commandTime += 8; // a new usercmd: predict again
  static int32_t t   = 1000;
  player.commandTime = (t += 64);
}

// one render frame: 0 = nothing drawn, 1 = the step-up mark, 2 = the wall mark
static int32_t look(void)
{
  beams = 0;
  draw_player_trajectory();
  if (!beams) return 0;
  return s_stepupMark.stepped ? 1 : 2;
}

// The frame in which a free-falling player reaches the ledge's face, by arithmetic alone: how far his feet
// are below the top when that frame starts, and whether he is rising. Returns qfalse if he never gets there.
static qboolean arrival(float top, float* below, qboolean* rising)
{
  float x = player.origin[0], z = player.origin[2], vz = player.velocity[2];
  for (int32_t i = 0; i < 270; ++i)
  {
    float const end_vz = vz - 800 * .008f;
    float const nx     = x + player.velocity[0] * .008f;
    if (nx + 15 >= LEDGE_X - CLIP_EPSILON)
    {
      // the box moves in a straight line through the frame: where its feet are when its side gets to the
      // face. The step is refused on the velocity the frame ends with.
      float const f = (LEDGE_X - CLIP_EPSILON - 15 - x) / (nx - x);
      *below        = top - (z - 24 + (vz + end_vz) * .5f * .008f * f);
      *rising       = end_vz > 0;
      return qtrue;
    }
    z += (vz + end_vz) * .5f * .008f;
    x  = nx;
    vz = rintf(end_vz);
    if (z - 24 < 0.2f) return qfalse; // on the floor before he gets there
  }
  return qfalse;
}

int main(void)
{
  init_player_trajectory();
  trajectory_strafe_modes.integer = 0; // only the checker
  stepup_model.integer            = 0; // passive: nothing but gravity, so arithmetic can follow it

  // ---- verdicts
  int32_t n_step = 0, n_wall = 0, n_none = 0, skipped = 0;
  for (int32_t i = 0; i < 4000; ++i)
  {
    float const top = frand(24, 160);
    world(top, -8192, 8192);
    float const vx = rintf(frand(200, 900)), vz = rintf(frand(-500, 300));
    float const T = frand(.05f, .5f);
    // aim the feet at somewhere between 40 below and 30 above the top when he arrives
    float const want = top + frand(-40, 30);
    float const z0   = want + 24 - (vz * T - 400 * T * T);
    put_player(LEDGE_X - 15 - vx * T, 0, z0, vx, vz);
    if (z0 - 24 < 1)
    {
      ++skipped;
      continue;
    }

    float    below;
    qboolean rising;
    if (!arrival(top, &below, &rising))
    {
      ++skipped;
      continue;
    }
    // near a boundary: not this test's to call
    if (fabsf(below) < 2 || fabsf(below - 18) < 2 || 0)
    {
      ++skipped;
      continue;
    }
    // a wall whose top is further up than the checker looks counts as no ledge
    if (below > stepup_ledge_height.value - 2)
    {
      ++skipped;
      continue;
    }

    int32_t const expect   = below < 0 ? 0 : (rising || below > 18 ? 2 : 1);
    stepup_checker.integer = 2;
    int32_t const got      = look();
    if (got != expect && getenv("STEPUP_VERBOSE") && failed < 6)
      printf(
        "  start (%.2f %.2f %.2f) v (%.0f %.0f) top %.1f | found %i stepped %i frame %i contact (%.2f %.2f %.2f) feet %.2f top %.2f\n",
        player.origin[0],
        player.origin[1],
        player.origin[2],
        player.velocity[0],
        player.velocity[2],
        top,
        s_stepup.found,
        s_stepup.stepped,
        s_stepup.atFrame,
        s_stepup.contact[0],
        s_stepup.contact[1],
        s_stepup.contact[2],
        s_stepup.feetZ,
        s_stepup.topZ);
    check(
      got == expect,
      "case %i: feet %.1f below a top at %.0f, %s: expected %i, got %i",
      i,
      below,
      top,
      rising ? "rising" : "falling",
      expect,
      got);
    if (expect == 1)
      ++n_step;
    else if (expect == 2)
      ++n_wall;
    else
      ++n_none;

    // mode 1 never shows the wall
    player.commandTime += 8;
    stepup_checker.integer = 1;
    int32_t const got1     = look();
    check(got1 == (expect == 1 ? 1 : 0), "case %i, mode 1: expected %i, got %i", i, expect == 1, got1);
  }
  printf("verdicts: %i step-ups, %i walls, %i neither, %i near a boundary left out\n", n_step, n_wall, n_none, skipped);

  // ---- the mark, for a step-up onto a ledge that ends 40 units to one side of the player
  {
    float const top = 64;
    world(top, -40, 8192);
    put_player(LEDGE_X - 15 - 60, 0, top + 24 - 8 + 24, 400, -100); // arrives with the feet a few units below the top
    stepup_checker.integer = 2;
    int32_t const got      = look();
    check(got == 1, "mark: a step-up (%i)", got);
    check(beam.reType == RT_RAIL_CORE, "mark: a rail core beam");
    check(
      fabsf(beam.origin[2] - (top + 1)) < .01f && fabsf(beam.oldorigin[2] - (top + 1)) < .01f,
      "mark: one unit above the top (%.3f)",
      beam.origin[2]);
    check(
      fabsf(beam.origin[0] - (LEDGE_X - 1)) < .01f && fabsf(beam.oldorigin[0] - (LEDGE_X - 1)) < .01f,
      "mark: one unit out from the face (%.3f)",
      beam.origin[0]);
    float const lo = beam.origin[1] < beam.oldorigin[1] ? beam.origin[1] : beam.oldorigin[1];
    float const hi = beam.origin[1] < beam.oldorigin[1] ? beam.oldorigin[1] : beam.origin[1];
    check(fabsf(hi - 64) < .01f, "mark: 64 units to the open side of the player (%.2f)", hi);
    check(lo >= -40.01f && lo <= -32, "mark: cut off where the ledge ends at -40 (%.2f)", lo);
    check(
      beam.shaderRGBA[1] == 255 && beam.shaderRGBA[0] == 51 && beam.shaderRGBA[2] == 0,
      "mark: lime (%i %i %i)",
      beam.shaderRGBA[0],
      beam.shaderRGBA[1],
      beam.shaderRGBA[2]);
    // solid: the same at any time
    clock_ms += 137;
    refEntity_t const before = beam;
    look();
    check(!memcmp(before.shaderRGBA, beam.shaderRGBA, 4), "mark: the step-up colour does not pulse");

    // the same from 300 units along the ledge: centred on the player, not on where it was
    world(top, -8192, 8192);
    put_player(LEDGE_X - 15 - 60, 300, top + 24 - 8 + 24, 400, -100);
    look();
    float const mid = (beam.origin[1] + beam.oldorigin[1]) * .5f, len = fabsf(beam.origin[1] - beam.oldorigin[1]);
    check(
      fabsf(mid - 300) < .01f && fabsf(len - 128) < .01f,
      "mark: 128 long, centred on the player (%.2f, %.2f)",
      mid,
      len);

    stepup_length.value = 40;
    player.commandTime += 8;
    look();
    check(fabsf(fabsf(beam.origin[1] - beam.oldorigin[1]) - 40) < .01f, "mark: mdd_stepup_length 40");
    stepup_length.value = 128;
  }

  // ---- the wall
  {
    float const top = 64;
    world(top, -8192, 8192);
    put_player(LEDGE_X - 15 - 60, 0, top + 24 - 30, 400, -50); // feet about 30 below the top
    stepup_checker.integer = 2;
    check(look() == 2, "wall: marked in mode 2");
    check(
      fabsf(beam.origin[2] - (top + 1)) < .01f,
      "wall: the mark is on the ledge's top, not where the feet are (%.2f)",
      beam.origin[2]);
    int32_t lowest = 255, highest = 0;
    for (int32_t i = 0; i < 400; ++i)
    {
      clock_ms += 5;
      look();
      if (beam.shaderRGBA[0] < lowest) lowest = beam.shaderRGBA[0];
      if (beam.shaderRGBA[0] > highest) highest = beam.shaderRGBA[0];
    }
    check(
      highest >= 215 && highest <= 222 && lowest >= 60 && lowest <= 72,
      "wall: cherry, pulsing between about a third and full (%i..%i)",
      lowest,
      highest);
    check(beam.shaderRGBA[1] < 20, "wall: red, not green");
    stepup_pulse_fail.value = 0;
    look();
    refEntity_t const a = beam;
    clock_ms += 137;
    look();
    check(
      !memcmp(a.shaderRGBA, beam.shaderRGBA, 4) && a.shaderRGBA[0] == 222,
      "wall: mdd_stepup_pulse_fail 0 is solid (%i)",
      a.shaderRGBA[0]);
    stepup_pulse_fail.value = 3;

    stepup_checker.integer = 1;
    player.commandTime += 8;
    check(look() == 0, "wall: nothing in mode 1");
    stepup_checker.integer = 0;
    check(look() == 0, "off: nothing");
  }

  // ---- a wall with no top within reach is not a ledge
  {
    world(400, -8192, 8192);
    put_player(LEDGE_X - 15 - 60, 0, 100, 400, -50);
    stepup_checker.integer = 2;
    check(look() == 0, "a plain wall: nothing");
    // ... and nothing ahead at all
    num_boxes = 1;
    put_player(0, 0, 100, 400, 0);
    check(look() == 0, "open floor: nothing");
  }

  // ---- standing still: nothing, and nothing left over from before
  {
    world(64, -8192, 8192);
    put_player(LEDGE_X - 15 - 60, 0, 64 + 24 - 6 + 24, 400, -100);
    stepup_checker.integer = 2;
    check(look() == 1, "a step-up again");
    VectorClear(player.velocity);
    player.commandTime += 8;
    check(look() == 0, "standing still: nothing");
  }

  printf("%i checks, %i failed\n", checks, failed);
  return failed != 0;
}
