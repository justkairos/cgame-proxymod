#ifndef CG_INPUT_H
#define CG_INPUT_H

#include "q_shared.h"

/*
  Virtual input for the automation modules.

  A cgame cannot write usercmds; the only way to generate input is to press the engine's own button
  commands (+forward, +moveup, +attack, +left, ...) through the command buffer. Every press carries a fake
  key number so the user's physical keys are never clobbered.

  Timing model (verified against the engine source):
    Com_Frame: Cbuf_Execute() -> CL_Frame: CL_SendCmd() -> CL_SetCGameTime() -> SCR_UpdateScreen()
  A console command sent while the cgame runs in frame N executes at the start of frame N+1, right before
  the usercmd of frame N+1 is built, and that usercmd gets serverTime == cg.time of frame N.
*/

typedef enum
{
  K_FORWARD,
  K_BACK,
  K_MOVELEFT,
  K_MOVERIGHT,
  K_SPEED,
  K_MOVEUP,
  K_MOVEDOWN,
  K_ATTACK,
  K_LEFT,
  K_RIGHT,
  K_LOOKUP,
  K_LOOKDOWN,
  K_STRAFE,
  K_COUNT
} vkey_t;

// What cgame last told the engine to scale the mouse by (CG_SETUSERCMDVALUE: below 1 while zoomed)
void  set_sensitivity_scale(float scale);
float sensitivity_scale(void);

// hold / release a key (no-op if already in that state)
void set_key(vkey_t k, qboolean down);

// press a key starting with the next usercmd, held for a short minimum time; resolved in input_frame_end()
void tap_key(vkey_t k);

// like tap_key, but the press waits `delay` ms of game time; `hold` > 0 forces that hold (no pairing), 0 = random
// stagger
void tap_key_at(vkey_t k, int32_t delay, int32_t hold);

/*
  Press jump with the next usercmd and keep it down until the engine has actually jumped, then until it has been
  down for `hold` ms in total; if no jump happens within `timeout` ms it is released anyway.

  A fixed-length tap can miss: with pmove_fixed, one usercmd in three runs no pmove at all (its time rounds to a
  slot that is already done), so a press that is only down for that usercmd is never looked at. "Jumped" is read
  from the predicted player state: PM_CheckJump sets PMF_JUMP_HELD in the pmove that jumps. The engine does not
  jump while that flag is set, so only call this while it is clear (jump_was_released()).
*/
void     tap_jump_latched(int32_t hold, int32_t timeout);
qboolean jump_latched(void);      // a latched press is down and the jump has not been seen yet
qboolean jump_was_released(void); // PMF_JUMP_HELD is clear: a jump key that goes down now can jump
void     release_jump(void);      // let go of a tapped jump with the next usercmd
void     hold_jump(void);         // jump down until set_key(K_MOVEUP, qfalse), taking over any tap in flight

// a random mdd_input_stagger_min..max ms, the delay/hold unit every automated jump/shot uses
int32_t input_stagger(void);

// uniform random integer in [lo, hi]
int32_t random_range(int32_t lo, int32_t hi);

// Press and release a key inside the next frame's Cbuf_Execute with an explicit down/up timestamp pair, so
// CL_KeyState sees exactly `msec` ms of it (val = msec / frame_msec). Sent immediately, not through the
// hold/tap bookkeeping, so only use it on keys that are not held through set_key.
void pulse_key(vkey_t k, int32_t msec);

// state of a key as driven through set_key / taps, and the cg.time (= usercmd serverTime) of its last press / release
qboolean key_is_held(vkey_t k);
int32_t  key_down_time(vkey_t k);
int32_t  key_up_time(vkey_t k);

void release_move_keys(void);
void release_look_keys(void);
void release_all_keys(void);

// per-frame bookkeeping, called once around all automation modules
void input_frame_begin(void);
void input_frame_end(void);

// estimated server-time step between usercmds (ms) and real frame time (ms), both clamped to [1,200]
int32_t input_dt(void);
int32_t input_frametime(void);

// How many pmoves each of the next `count` usercmds will run, the one made from this frame's input first. With
// pmove_fixed the server rounds a usercmd's time up to the pmove_msec grid and runs one pmove per grid slot it
// newly covers: none if the slot is already done, two if one is skipped - at 125 fps the usercmd times step
// 9, 9, 6 ms and every third usercmd is dropped. Without pmove_fixed, or with no pattern to go by, 1 each.
void input_predict_pmoves(int32_t* pmoves, int32_t count);

// +name / -name hold buttons (e.g. "+mdd_grenade_aim"): name is the part after the sign.
// *held is set while the button is down. Also registers both commands for tab completion.
void     register_button(char const* name, qboolean* held);
qboolean input_button_command(char const* cmd);

void init_input(void);

#endif // CG_INPUT_H
