/*
  +mdd_overbounce_zero: how many pmoves the key choice needs to bring a horizontal velocity to exactly 0, with
  mdd_overbounce_zero_fast 0 (the careful rules) and 1 (try every key combination), on VQ3 and CPM.

  cg_overbounce.c is compiled into this file. The keys it presses are read back and applied with its own
  zero_step(), which is PM_AirMove's arithmetic for one pmove; so this measures the choice of keys, and shows
  that the search ends on 0. It does not show that zero_step() matches the game. Two frame patterns: one pmove
  per usercmd (usercmd times 8 ms apart), and the 2 / 1 / 0 pmoves per usercmd that pmove_fixed gives at 125 fps,
  where the times step 9, 9, 6 ms.

  Build (from the repository root, after a native cmake build so that version.h exists):
    gcc -O2 -fsanitize=address,undefined -Iinclude -I<build dir> test/overbounce/zero_sim.c src/cg_input.c \
        src/q_math.c src/q_shared.c src/bg_pmove.c -lm -o zero_sim
*/
#include "../../src/cg_overbounce.c"

cg_t                 cg;
static playerState_t player;
static int32_t       run_always = 1;

playerState_t const* getPs(void)
{
  return &player;
}
void trap_Print(char const* t)
{
  (void)t;
}
int32_t cvar_getInteger(char const* n)
{
  if (!strcmp(n, "cl_run")) return run_always;
  if (!strcmp(n, "pmove_fixed")) return 1;
  if (!strcmp(n, "pmove_msec")) return 8;
  return 0;
}
float cvar_getValue(char const* n)
{
  (void)n;
  return 0;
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
void update_cvars(cvarTable_t const* t, size_t n)
{
  (void)t;
  (void)n;
}
int sys_mouse_move(int dx, int dy)
{
  (void)dx;
  (void)dy;
  return 0;
}
void trap_SendConsoleCommand(char const* text)
{
  (void)text;
}
void trap_AddCommand(char const* name)
{
  (void)name;
}
int32_t trap_Milliseconds(void)
{
  return cg.time;
}
void trap_CM_BoxTrace(
  trace_t*     r,
  vec3_t const s,
  vec3_t const e,
  vec3_t const mi,
  vec3_t const ma,
  clipHandle_t m,
  int32_t      b)
{
  (void)s;
  (void)e;
  (void)mi;
  (void)ma;
  (void)m;
  (void)b;
  memset(r, 0, sizeof(*r));
  r->fraction = 1;
}
int32_t trap_CM_PointContents(vec3_t const p, clipHandle_t m)
{
  (void)p;
  (void)m;
  return 0;
}

// usercmds: only their times matter here
#define CMD_RING 64
static usercmd_t cmds[CMD_RING];
static int32_t   cmd_number;
int32_t          trap_GetCurrentCmdNumber(void)
{
  return cmd_number;
}
qboolean trap_GetUserCmd(int32_t n, usercmd_t* c)
{
  if (n > cmd_number || n <= cmd_number - CMD_RING || n < 0) return qfalse;
  *c = cmds[n % CMD_RING];
  return qtrue;
}

static uint32_t rng = 99;
static float    frand(float lo, float hi)
{
  rng = rng * 1664525u + 1013904223u;
  return lo + (hi - lo) * (float)((rng >> 8) & 0xffff) / 65535.f;
}

// pmoves until the velocity is 0 and stays 0 with the keys the module holds; -1 if it never gets there.
// `steps` are the ms between usercmds, repeating.
static int32_t run(float vx, float vy, float yaw, qboolean cpm, qboolean fast, int32_t const* steps, int32_t period)
{
  memset(&player, 0, sizeof(player));
  release_all_keys();
  player.groundEntityNum = ENTITYNUM_NONE;
  player.pm_type         = PM_NORMAL;
  player.speed           = 320;
  player.gravity         = 800;
  player.viewangles[YAW] = yaw;
  player.velocity[0]     = rintf(vx);
  player.velocity[1]     = rintf(vy);
  player.velocity[2]     = -100;
  if (cpm) player.pm_flags |= PMF_PROMODE;
  zero_fast.integer    = fast;
  held_overbounce_zero = qtrue;
  zero_active          = qfalse;

  vec2_t const forward = { cosf(DEG2RAD(yaw)), sinf(DEG2RAD(yaw)) };
  vec2_t const right   = { sinf(DEG2RAD(yaw)), -cosf(DEG2RAD(yaw)) };
  int32_t      pmoves = 0, at_rest = -1, rest_frames = 0;
  int32_t      done = (cg.time + 7) / 8;
  // a history of usercmds, for the prediction of their times
  for (int32_t frame = 0; frame < 4000; ++frame)
  {
    // the usercmd of this frame: stamped with the last cg.time, carrying the keys set during the last cgame
    usercmd_t c;
    memset(&c, 0, sizeof(c));
    c.serverTime                  = cg.time;
    cmds[++cmd_number % CMD_RING] = c;
    int32_t const slot            = (cg.time + 7) / 8;
    int32_t const n               = slot > done ? slot - done : 0;
    if (slot > done) done = slot;

    zero_option_t o;
    o.f    = (int8_t)(key_is_held(K_FORWARD) - key_is_held(K_BACK));
    o.r    = (int8_t)(key_is_held(K_MOVERIGHT) - key_is_held(K_MOVELEFT));
    o.walk = key_is_held(K_SPEED) == (run_always != 0);
    o.duck = key_is_held(K_MOVEDOWN);
    for (int32_t k = 0; k < (frame < 16 ? 0 : n); ++k) // the first frames only build the history
    {
      vec2_t const v = { player.velocity[0], player.velocity[1] };
      vec2_t       to;
      zero_step(&player, v, &o, forward, right, cpm, to);
      player.velocity[0] = to[0];
      player.velocity[1] = to[1];
      ++pmoves;
    }
    if (player.velocity[0] == 0 && player.velocity[1] == 0)
    {
      if (at_rest < 0) at_rest = pmoves;
      if (++rest_frames >= 9) return at_rest; // stayed there through every kind of usercmd
    }
    else
    {
      at_rest     = -1;
      rest_frames = 0;
    }

    cg.time += steps[frame % period];
    if (frame >= 15) run_overbounce(); // decides the keys for the next usercmd
  }
  return -1;
}

int main(void)
{
  init_overbounce();
  static int32_t const even[]   = { 8 };
  static int32_t const uneven[] = { 9, 9, 6 };
  static float const   speeds[] = { 40, 150, 400, 800 };
  for (int32_t pat = 0; pat < 2; ++pat)
    for (int32_t cpm = 0; cpm < 2; ++cpm)
      for (size_t si = 0; si < ARRAY_LEN(speeds); ++si)
      {
        double        sum[2]  = { 0, 0 };
        int32_t       fail[2] = { 0, 0 }, worst[2] = { 0, 0 };
        int32_t const runs = 400;
        for (int32_t i = 0; i < runs; ++i)
        {
          float const dir = frand(-180, 180), yaw = frand(-180, 180), sp = speeds[si] * frand(.8f, 1.2f);
          for (int32_t fast = 0; fast < 2; ++fast)
          {
            int32_t const n =
              run(sp * cosf(DEG2RAD(dir)), sp * sinf(DEG2RAD(dir)), yaw, cpm, fast, pat ? uneven : even, pat ? 3 : 1);
            if (n < 0)
              ++fail[fast];
            else
            {
              sum[fast] += n;
              if (n > worst[fast]) worst[fast] = n;
            }
          }
        }
        // the engine's limit on VQ3: 2.56 ups a pmove
        printf(
          "%s %s ~%3.0f ups: careful mean %6.1f worst %4i never %3i | fast mean %6.1f worst %4i never %3i | %s\n",
          pat ? "steps 9 9 6" : "steps 8    ",
          cpm ? "CPM" : "VQ3",
          (double)speeds[si],
          sum[0] / (runs - fail[0] ? runs - fail[0] : 1),
          worst[0],
          fail[0],
          sum[1] / (runs - fail[1] ? runs - fail[1] : 1),
          worst[1],
          fail[1],
          cpm ? "" : vaf("limit %.0f pmoves", (double)speeds[si] / 2.56));
      }
  return 0;
}
