/*
  +mdd_jumpshoot_overbounce against a small stand-in for the engine and the server.

  cg_rjob.c is compiled into this file, so its static functions and state can be looked at. Everything it
  asks the engine for is answered here:

    world     axis-aligned solid boxes, traced the way CM_TraceThroughBrush does (0.125 epsilon)
    frames    8 ms each; a command sent by the module in frame N is executed at the start of frame N + 1, right
              before that frame's usercmd is built, and that usercmd carries the cg.time of frame N
    server    runs one pmove per usercmd (jump, free fall with the gravity half step, ground trace, velocity
              snap), fires the weapon with the real FireWeapon, steps the missile once per frame from 50 ms of
              prestep, and applies G_RadiusDamage's knockback - written here independently of the module

  What it shows: how often the search finds an overbounce on the floor meant, whether the jump the module then
  performs really lands as one in this world, how long the planning takes, and that the view ends where it
  started. It can't show that the real server agrees with the model: frame times here are even, so the question
  of how server frames fall between usercmds never comes up.

  Build (from the repository root, after a native cmake build so that version.h exists):
    gcc -O2 -fsanitize=address,undefined -Iinclude -I<build dir> test/jsob/jsob_sim.c src/q_math.c \
        src/bg_misc.c src/g_weapon.c src/g_missile.c src/bg_pmove.c -lm -o jsob_sim
*/
#include "../../src/cg_rjob.c"

#include <stdio.h>
#include <time.h>

// ------------------------------------------------------------------------------------------------ world

typedef struct
{
  vec3_t mins, maxs;
} box_t;

static box_t   boxes[16];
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
  int32_t      brushmask)
{
  (void)model;
  (void)brushmask;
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
    for (int32_t side = 0; side < 6 && !miss; ++side)
    {
      // plane of the box, pushed out by the moving box's extent on that side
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

int32_t trap_CM_PointContents(vec3_t const p, clipHandle_t model)
{
  (void)p;
  (void)model;
  return 0;
}

// ------------------------------------------------------------------------------------------------ engine

cg_t cg;

static playerState_t player;
static snapshot_t    snap;

playerState_t const* getPs(void)
{
  return &player;
}

snapshot_t const* getSnap(void)
{
  snap.ps         = player;
  snap.serverTime = cg.time;
  return &snap;
}

void trap_SnapVector(float* v)
{
  for (int32_t i = 0; i < 3; ++i) v[i] = rintf(v[i]);
}

static int32_t quiet = 1;
void           trap_Print(char const* text)
{
  if (!quiet) fputs(text, stdout);
}

char const* CG_ConfigString(int32_t index)
{
  (void)index;
  return "\\mapname\\sim";
}

int32_t trap_Milliseconds(void)
{
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (int32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

int32_t trap_FS_FOpenFile(char const* path, fileHandle_t* f, fsMode_t mode)
{
  (void)path;
  (void)mode;
  *f = 0;
  return -1;
}
void trap_FS_Write(void const* buffer, int32_t len, fileHandle_t f)
{
  (void)buffer;
  (void)len;
  (void)f;
}
void trap_FS_FCloseFile(fileHandle_t f)
{
  (void)f;
}

// cvars
typedef struct
{
  char const* name;
  char        value[64];
} simvar_t;

static simvar_t vars[] = {
  { "pmove_fixed", "1" },     { "pmove_msec", "8" },           { "sv_fps", "125" },
  { "sv_running", "1" },      { "g_synchronousClients", "0" }, { "com_maxfps", "125" },
  { "cl_pitchspeed", "140" }, { "cl_yawspeed", "140" },        { "cl_anglespeedkey", "1.5" },
};

static simvar_t* find_var(char const* name)
{
  for (size_t i = 0; i < ARRAY_LEN(vars); ++i)
    if (!strcmp(vars[i].name, name)) return &vars[i];
  return NULL;
}

int32_t cvar_getInteger(char const* name)
{
  simvar_t const* const v = find_var(name);
  return v ? atoi(v->value) : 0;
}

float cvar_getValue(char const* name)
{
  simvar_t const* const v = find_var(name);
  return v ? (float)atof(v->value) : 0;
}

void trap_Cvar_Set(char const* name, char const* value)
{
  simvar_t* const v = find_var(name);
  if (v) snprintf(v->value, sizeof(v->value), "%s", value);
}

void trap_Cvar_VariableStringBuffer(char const* name, char* buffer, int32_t size)
{
  simvar_t const* const v = find_var(name);
  snprintf(buffer, (size_t)size, "%s", v ? v->value : "");
}

void init_cvars(cvarTable_t const* table, size_t size)
{
  for (size_t i = 0; i < size; ++i)
  {
    vmCvar_t* const c = table[i].vmCvar;
    snprintf(c->string, sizeof(c->string), "%s", table[i].defaultString);
    c->value   = (float)atof(c->string);
    c->integer = atoi(c->string);
  }
}

void update_cvars(cvarTable_t const* table, size_t size)
{
  (void)table;
  (void)size;
}

void register_button(char const* name, qboolean* state)
{
  (void)name;
  (void)state;
}

// input: what the module asked for during this frame's cgame, carried out at the start of the next frame
#define CMD_RING 256
static usercmd_t cmds[CMD_RING];
static int32_t   cmd_number;

static int32_t view[2];        // usercmd angles
static int32_t jump_until;     // +moveup is down for usercmds stamped before this time
static int32_t attack_at = -1; // +attack goes down with the usercmd stamped at or after this time
static int32_t queued_turn[2]; // angle units the pulses of this frame add
static int32_t queued_jump = -1, queued_attack = -1;
static int32_t sloppy_turns; // 1 in this many pulses comes out at an eighth, as measured in the game; 0 = never
static int32_t pulse_count;

int32_t input_dt(void)
{
  return 8;
}

static uint32_t rng = 12345;
static uint32_t rnd(void)
{
  rng = rng * 1664525u + 1013904223u;
  return rng >> 8;
}
static float frand(float lo, float hi)
{
  return lo + (hi - lo) * (float)(rnd() & 0xffff) / 65535.f;
}

int32_t input_stagger(void)
{
  return 8 + (int32_t)(rnd() % 57);
}

void tap_key(vkey_t k)
{
  if (k == K_ATTACK) queued_attack = 0;
  if (k == K_MOVEUP) queued_jump = 24;
}

void tap_key_at(vkey_t k, int32_t delay, int32_t hold)
{
  if (k == K_ATTACK) queued_attack = delay;
  if (k == K_MOVEUP) queued_jump = hold > 0 ? hold : 24;
}

void pulse_key(vkey_t k, int32_t msec)
{
  (void)msec;
  float degrees = 0;
  int   axis = PITCH, sign = 1;
  if (k == K_LOOKDOWN || k == K_LOOKUP)
  {
    degrees = cvar_getValue("cl_pitchspeed") / 1000.f;
    sign    = k == K_LOOKDOWN ? 1 : -1;
  }
  else if (k == K_LEFT || k == K_RIGHT)
  {
    axis    = YAW;
    degrees = cvar_getValue("cl_yawspeed") / 1000.f;
    sign    = k == K_LEFT ? 1 : -1;
  }
  if (sloppy_turns && ++pulse_count % sloppy_turns == 0) degrees /= 8;
  queued_turn[axis] += sign * (int32_t)lrintf(degrees * (65536.f / 360.f));
}

int32_t trap_GetCurrentCmdNumber(void)
{
  return cmd_number;
}

qboolean trap_GetUserCmd(int32_t n, usercmd_t* out_cmd)
{
  if (n > cmd_number || n <= cmd_number - CMD_RING || n < 0) return qfalse;
  *out_cmd = cmds[n % CMD_RING];
  return qtrue;
}

// ------------------------------------------------------------------------------------------------ server

static vec3_t const sv_mins = { -15, -15, -24 };
static vec3_t const sv_maxs = { 15, 15, 32 };

typedef struct
{
  qboolean  active;
  gentity_t ent;
  int32_t   fired_at; // level time
  vec3_t    last;
} missile_t;

static missile_t missile;
static int32_t   level_time;

// what happened to the jump
static qboolean sv_jumped, sv_blasted, sv_done, sv_overbounce;
static int32_t  sv_knockback;
static float    sv_land_speed, sv_land_z;

static void sv_pmove(usercmd_t const* cmd)
{
  qboolean const on_ground = player.groundEntityNum != ENTITYNUM_NONE;
  if (on_ground)
  {
    if (cmd->upmove < 10) player.pm_flags &= ~PMF_JUMP_HELD;
    if (cmd->upmove >= 10 && !(player.pm_flags & PMF_JUMP_HELD))
    {
      player.pm_flags |= PMF_JUMP_HELD;
      player.groundEntityNum = ENTITYNUM_NONE;
      player.velocity[2]     = JUMP_VELOCITY;
      sv_jumped              = qtrue;
    }
    else
    {
      return; // standing
    }
  }

  // PM_AirMove without keys + PM_SlideMove with gravity
  float const end_vz = player.velocity[2] - (float)player.gravity * .008f;
  vec3_t      move, end;
  VectorCopy(player.velocity, move);
  move[2] = (player.velocity[2] + end_vz) * .5f;
  VectorMA(player.origin, .008f, move, end);
  trace_t tr;
  trap_CM_BoxTrace(&tr, player.origin, end, sv_mins, sv_maxs, 0, MASK_PLAYERSOLID);
  VectorCopy(tr.endpos, player.origin);
  player.velocity[2] = end_vz;
  if (tr.fraction < 1.f)
  {
    // clipped against what was hit
    float const backoff = DotProduct(player.velocity, tr.plane.normal);
    for (int32_t i = 0; i < 3; ++i)
      player.velocity[i] -= tr.plane.normal[i] * (backoff < 0 ? backoff * 1.001f : backoff / 1.001f);
  }
  // PM_GroundTrace
  vec3_t point;
  VectorCopy(player.origin, point);
  point[2] -= .25f;
  trap_CM_BoxTrace(&tr, player.origin, point, sv_mins, sv_maxs, 0, MASK_PLAYERSOLID);
  if (
    tr.fraction < 1.f && tr.plane.normal[2] >= .7f &&
    !(player.velocity[2] > 0 && DotProduct(player.velocity, tr.plane.normal) > 10))
  {
    player.groundEntityNum = ENTITYNUM_WORLD;
    if (sv_jumped && !sv_done)
    {
      // Down. If the slide move above never touched the floor the fall speed is still there, and the next
      // pmove - PM_WalkMove - turns it along the floor: that is the overbounce.
      sv_done       = qtrue;
      sv_overbounce = player.velocity[2] < -100;
      sv_land_speed = -player.velocity[2];
      sv_land_z     = player.origin[2];
    }
  }
  trap_SnapVector(player.velocity);
}

static void sv_fire(void)
{
  gentity_t ent;
  memset(&ent, 0, sizeof(ent));
  BG_PlayerStateToEntityState(&player, &ent.s, qtrue);
  VectorCopy(ent.s.pos.trBase, ent.r.currentOrigin);
  memset(&missile, 0, sizeof(missile));
  FireWeapon(&player, &missile.ent, &ent);
  missile.active   = missile.ent.s.pos.trType == TR_LINEAR;
  missile.fired_at = level_time;
  VectorCopy(missile.ent.s.pos.trBase, missile.last);
}

static void sv_run_missile(void)
{
  if (!missile.active) return;
  // G_RunMissile: where the missile is at level.time; it was stamped 50 ms before it was fired
  float const dt = (float)(level_time - (missile.fired_at - 50)) * .001f;
  vec3_t      pos;
  VectorMA(missile.ent.s.pos.trBase, dt, missile.ent.s.pos.trDelta, pos);
  trace_t tr;
  trap_CM_BoxTrace(&tr, missile.last, pos, NULL, NULL, 0, MASK_SHOT);
  VectorCopy(pos, missile.last);
  if (tr.fraction == 1.f)
  {
    if (level_time - missile.fired_at > 2000) missile.active = qfalse;
    return;
  }
  missile.active = qfalse;

  // G_MissileImpact: SnapVectorTowards(trace->endpos, ent->s.pos.trBase)
  vec3_t blast;
  for (int32_t i = 0; i < 3; ++i)
    blast[i] = missile.ent.s.pos.trBase[i] <= tr.endpos[i] ? (float)(int32_t)tr.endpos[i]
                                                           : (float)((int32_t)tr.endpos[i] + 1);

  // G_RadiusDamage against the box linked at the snapped origin, G_Damage's knockback from the exact one
  vec3_t linked, v;
  VectorCopy(player.origin, linked);
  for (int32_t i = 0; i < 3; ++i) linked[i] = (float)(int32_t)linked[i];
  for (int32_t i = 0; i < 3; ++i)
  {
    float const absmin = linked[i] + sv_mins[i] - 1, absmax = linked[i] + sv_maxs[i] + 1;
    v[i] = blast[i] < absmin ? absmin - blast[i] : blast[i] > absmax ? blast[i] - absmax : 0;
  }
  float const dist   = VectorLength(v);
  float const radius = (float)missile.ent.splashRadius;
  if (dist >= radius) return;
  int32_t const points = (int32_t)((float)missile.ent.splashDamage * (1.f - dist / radius));
  if (points <= 0) return;
  vec3_t dir;
  VectorSubtract(player.origin, blast, dir);
  dir[2] += 24;
  VectorNormalize(dir);
  VectorMA(player.velocity, 5.f * (float)points, dir, player.velocity);
  sv_blasted   = qtrue;
  sv_knockback = points;
}

// One client frame.
static void frame(void)
{
  // 1. commands sent during the last cgame
  view[PITCH]        = (view[PITCH] + queued_turn[PITCH]) & 65535;
  view[YAW]          = (view[YAW] + queued_turn[YAW]) & 65535;
  queued_turn[PITCH] = queued_turn[YAW] = 0;
  if (queued_jump >= 0) jump_until = cg.time + queued_jump;
  if (queued_attack >= 0) attack_at = cg.time + queued_attack;
  queued_jump = queued_attack = -1;

  // 2. this frame's usercmd, stamped with the cg.time of the last frame
  usercmd_t c;
  memset(&c, 0, sizeof(c));
  c.serverTime    = cg.time;
  c.angles[PITCH] = (int32_t)(int16_t)view[PITCH];
  c.angles[YAW]   = (int32_t)(int16_t)view[YAW];
  c.upmove        = cg.time < jump_until ? 127 : 0;
  if (attack_at >= 0 && cg.time >= attack_at)
  {
    c.buttons |= BUTTON_ATTACK;
    attack_at = -1;
  }
  cmds[++cmd_number % CMD_RING] = c;

  // 3. the server runs it, then its own frame
  player.viewangles[PITCH] = (float)(int16_t)view[PITCH] * (360.f / 65536.f);
  player.viewangles[YAW]   = (float)(int16_t)view[YAW] * (360.f / 65536.f);
  sv_pmove(&c);
  player.commandTime = c.serverTime;
  if ((c.buttons & BUTTON_ATTACK) && !missile.active) sv_fire();
  level_time += 8;
  sv_run_missile();

  // 4. the client moves on and the cgame runs
  cg.time += 8;
  run_rjob();
}

// ------------------------------------------------------------------------------------------------ scenarios

typedef struct
{
  int32_t runs, planned_ob, landed_ob, on_floor, no_plan, plain, view_off;
  int32_t worst_ms, total_ms, frames;
} tally_t;

static void reset_player(float x, float y, float z, float pitch, float yaw, int32_t weapon)
{
  memset(&player, 0, sizeof(player));
  VectorSet(player.origin, x, y, z);
  player.groundEntityNum   = ENTITYNUM_WORLD;
  player.gravity           = 800;
  player.speed             = 320;
  player.viewheight        = 26;
  player.weapon            = weapon;
  player.weaponstate       = WEAPON_READY;
  player.pm_type           = PM_NORMAL;
  player.clientNum         = 0;
  cg.clientNum             = 0;
  view[PITCH]              = (int32_t)lrintf(pitch * (65536.f / 360.f)) & 65535;
  view[YAW]                = (int32_t)lrintf(yaw * (65536.f / 360.f)) & 65535;
  player.viewangles[PITCH] = (float)(int16_t)view[PITCH] * (360.f / 65536.f);
  player.viewangles[YAW]   = (float)(int16_t)view[YAW] * (360.f / 65536.f);
  jump_until               = 0;
  attack_at                = -1;
  queued_jump = queued_attack = -1;
  memset(&missile, 0, sizeof(missile));
  sv_jumped = sv_blasted = sv_done = sv_overbounce = qfalse;
  sv_land_speed = sv_land_z = 0;
}

// Press the key once and let things run until the jump is over. Returns the planning time of the slowest frame.
static void one_use(tally_t* t, float want_stand_z)
{
  int32_t const start_view[2] = { view[PITCH], view[YAW] };
  // some frames standing, so there is a usercmd history
  for (int32_t i = 0; i < 20; ++i) frame();

  held             = qtrue;
  int32_t  worst   = 0;
  qboolean planned = qfalse, planned_ob = qfalse, armed = qfalse;
  int32_t  used = 0;
  for (int32_t i = 0; i < 4000; ++i)
  {
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    frame();
    clock_gettime(CLOCK_MONOTONIC, &b);
    int32_t const ms = (int32_t)((b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000);
    if (ms > worst) worst = ms;
    if (i == 2) held = qfalse;
    if (state == RJ_ARMED) armed = qtrue;
    if (state == RJ_JUMPED && !planned)
    {
      planned    = qtrue;
      planned_ob = plan.landing == LAND_OVERBOUNCE;
    }
    ++used;
    if (i > 5 && state == RJ_IDLE && view[PITCH] == start_view[PITCH] && view[YAW] == start_view[YAW] && !turn_active)
      break;
  }
  ++t->runs;
  t->total_ms += worst;
  if (worst > t->worst_ms) t->worst_ms = worst;
  t->frames += used;
  if (!planned)
  {
    ++t->no_plan;
    (void)armed;
  }
  else if (planned_ob)
    ++t->planned_ob;
  else
    ++t->plain;
  if (!quiet)
    printf(
      "  server: jumped %i blasted %i (%i pts) done %i overbounce %i land speed %.0f at z %.3f\n",
      sv_jumped,
      sv_blasted,
      sv_knockback,
      sv_done,
      sv_overbounce,
      sv_land_speed,
      sv_land_z);
  if (planned && sv_done && sv_overbounce) ++t->landed_ob;
  if (planned && sv_done && fabsf(sv_land_z - want_stand_z) < .5f) ++t->on_floor;
  if (view[PITCH] != start_view[PITCH] || view[YAW] != start_view[YAW]) ++t->view_off;
}

static void show(char const* name, tally_t const* t)
{
  printf(
    "%-46s runs %4i | overbounce planned %4i (%.1f%%) plain %3i nothing %3i | landed as overbounce %4i, on the floor meant %4i "
    "| view not restored %i | planning: worst frame %i ms, mean %.1f ms | %.0f frames per use\n",
    name,
    t->runs,
    t->planned_ob,
    100.f * (float)t->planned_ob / (float)t->runs,
    t->plain,
    t->no_plan,
    t->landed_ob,
    t->on_floor,
    t->view_off,
    t->worst_ms,
    (float)t->total_ms / (float)t->runs,
    (float)t->frames / (float)t->runs);
}

int main(int argc, char** argv)
{
  int32_t const runs = argc > 1 ? atoi(argv[1]) : 300;
  quiet              = argc > 2 ? 0 : 1;
  init_rjob();
  if (!quiet) rj_debug.integer = 1;
  cg.time    = 100000;
  level_time = 100000;

  static int32_t const weapons[]      = { WP_ROCKET_LAUNCHER, WP_PLASMAGUN, WP_BFG };
  static char const*   weapon_names[] = { "rocket", "plasma", "bfg" };

  for (int32_t sloppy = 0; sloppy <= 5; sloppy += 5)
  {
    sloppy_turns = sloppy;
    printf("\n== view turns %s ==\n", sloppy ? "sloppy: every fifth pulse comes out at an eighth" : "exact");
    for (size_t wi = 0; wi < ARRAY_LEN(weapons); ++wi)
    {
      // 1. one big floor, looking anywhere
      {
        tally_t t;
        memset(&t, 0, sizeof(t));
        num_boxes = 0;
        add_box(-8192, -8192, -64, 8192, 8192, 0);
        for (int32_t i = 0; i < runs; ++i)
        {
          reset_player(frand(-500, 500), frand(-500, 500), 24.125f, frand(-30, 85), frand(-180, 180), weapons[wi]);
          one_use(&t, 24.125f);
        }
        show(vaf("%s, same floor", weapon_names[wi]), &t);
      }
      // 2. on a ledge, looking down at a lower floor in front
      static float const drops[] = { 64, 128, 256, 512 };
      for (size_t di = 0; di < ARRAY_LEN(drops); ++di)
      {
        tally_t t;
        memset(&t, 0, sizeof(t));
        num_boxes = 0;
        add_box(-8192, -8192, -64, 0, 8192, 0);                         // the ledge, up to x = 0
        add_box(-8192, -8192, -drops[di] - 64, 8192, 8192, -drops[di]); // the floor below
        for (int32_t i = 0; i < runs; ++i)
        {
          float const back = frand(16, 48); // how far from the edge
          float const x = -back, y = frand(-300, 300);
          float const eye = 24.125f + 26;
          // look at a point on the lower floor, far enough out for the line of sight to clear the edge
          float const nearest = back * (eye + drops[di]) / (eye - 4) - back;
          float const px      = nearest + frand(8, 200);
          float const pitch   = RAD2DEG(atan2f(eye + drops[di], px + back));
          reset_player(x, y, 24.125f, pitch, frand(-15, 15), weapons[wi]);
          one_use(&t, -drops[di] + 24.125f);
        }
        show(vaf("%s, floor %g below", weapon_names[wi], (double)drops[di]), &t);
      }
    }
  }
  return 0;
}
