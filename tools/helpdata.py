# Single source for the fork's help: every cvar, button and console command added on top of upstream.
# tools/gen_help.py turns this into help/<name>.txt (DeFRaG help format) and docs/reference.html.
#
# Entry fields
#   name      cvar / command name without the leading +
#   kind      "cvar" | "button" | "cvar+button" | "command"
#   group     one of GROUPS
#   usage     list of syntax lines
#   default   default value (cvars)
#   summary   one line
#   sections  list of (title, text); text paragraphs separated by a blank line
#   examples  list of (console text, what it does)
#   related   list of names
#   file      help file this entry is documented in when it shares one (still gets its own stub file)

GROUPS = [
  ("grenade", "Grenade tools"),
  ("rocket", "Jump and rocket tools"),
  ("rjob", "Jump-shot overbounce"),
  ("overbounce", "Overbounce and jumping"),
  ("replay", "Input replay"),
  ("input", "Input timing"),
  ("hud", "HUD"),
  ("console", "Console"),
  ("trajectory", "Player trajectory"),
  ("engine", "oDFe engine fork"),
]

BUTTON_NOTE = (
  "This is a hold button like +forward or +attack: bind it to a key and it is active while the key is held. Several "
  "can share one key, e.g. bind shift \"+mdd_grenade_chase;+mdd_grenade_aim\".\n\n"
  "Everything the proxymod does goes through the engine's own buttons (+forward, +moveup, +attack, +left, ...), so "
  "the server sees ordinary input and your physical keys keep working. Automated jump and attack presses are held a "
  "random mdd_input_stagger_min..max ms, a jump + attack pair is never sent in the same usercmd, and no timing "
  "pattern repeats within 256 pairs."
)

GRENADE_NOTE = (
  "All grenade tools act on YOUR OWN grenades, tracked from the moment they leave the launcher. The explosion time "
  "is the launch time + 50 + 2500 ms, exactly what the server uses. The explosion point is predicted by replaying "
  "the server's missile code (bounces, the 0.65 velocity loss, the come-to-rest check) against the world.\n\n"
  "Each feature is active while its cvar is 1 OR its +mdd_grenade_<feature> button is held. With several grenades "
  "out, mdd_grenade_last picks which one is targeted."
)

REPLAY_NOTE = (
  "Replays record your usercmds (movement keys, buttons, weapon, view angles) and play them back through the "
  "engine's own buttons. Files are plain text in defrag/replays/<name>.mdd.\n\n"
  "For exact playback: com_maxfps 125 when recording and playing, timescale 1, pmove_fixed 1 with "
  "g_synchronousClients 0 (a local server with these settings is the ideal case; g_synchronousClients 1 samples your "
  "commands at the server's pace and is NOT reproducible). Hands off mouse and keys while it plays and don't hold "
  "other +mdd_ buttons. Your cl_yawspeed / cl_pitchspeed / cl_anglespeedkey are restored when it stops.\n\n"
  "View angles are reproduced exactly by 1 ms pulses of the keyboard-look buttons. With pmove_fixed, inputs are "
  "matched per 8 ms slot the way the server rounds them. On a remote server the first ~ping ms after a teleport are "
  "already sent before the proxymod can see the teleport, so those are your own input."
)

RJOB_NOTE = "Part of +mdd_jumpshoot_overbounce; see that entry for the whole feature."
TRAJ_NOTE = (
  "Part of the predicted player trajectory by akuzmichov (merged from github.com/akuzmichov/cgame-proxymod, branch "
  "player_trajectory). The full reference is docs/mdd_player_trajectory.md in the repository."
)

ENTRIES = []


def E(**kw):
  ENTRIES.append(kw)


# --------------------------------------------------------------------------------------------- grenade
E(name="mdd_grenade_chase", kind="cvar+button", group="grenade", default="0",
  usage=["mdd_grenade_chase <0|1>", "bind <key> +mdd_grenade_chase"],
  summary="Walks you onto the spot where your grenade will explode.",
  sections=[
    ("Information",
     "When active after you fire a grenade, the proxymod walks or runs you onto the spot where the grenade will "
     "explode, using movement keys only (forward / back / moveleft / moveright, walking when close). It predicts how "
     "far you still slide after the keys are released, so it stops within about 2 units of the spot. Your view is not "
     "touched; the keys are chosen relative to wherever you are looking.\n\n"
     "Chase stops once mdd_grenade_jump has jumped, so it doesn't fight you in the air. If the explosion point is next "
     "to a wall you may end up pushing into the wall; that is harmless."),
    ("Notes", GRENADE_NOTE),
  ],
  examples=[
    ("bind mouse4 +mdd_grenade_chase", "Hold mouse4 after firing a grenade to be walked under it."),
    ("mdd_grenade_chase 1", "Always chase every grenade you fire."),
    ("bind shift \"+mdd_grenade_chase;+mdd_grenade_aim;+mdd_grenade_jump;+mdd_grenade_shoot\"",
     "One key for the whole grenade jump: walk to it, look at it, jump and fire your weapon right before it blows."),
  ],
  related=["mdd_grenade_aim", "mdd_grenade_jump", "mdd_grenade_shoot", "mdd_grenade_last"])

E(name="mdd_grenade_aim", kind="cvar+button", group="grenade", default="0",
  usage=["mdd_grenade_aim <0|1>", "bind <key> +mdd_grenade_aim"],
  summary="Keeps your view on the predicted explosion point of your grenade.",
  sections=[
    ("Information",
     "When active after you fire a grenade, the proxymod keeps your view aimed at the predicted explosion point "
     "(within about 0.25 degrees). It uses +left / +right / +lookup / +lookdown with cl_yawspeed and cl_pitchspeed set "
     "per frame; your original values are restored when it stops. Mouse input still adds on top and is corrected the "
     "next frame."),
    ("Notes", GRENADE_NOTE),
  ],
  examples=[
    ("bind mouse5 +mdd_grenade_aim", "Hold mouse5 to look at where your grenade is going to explode."),
    ("bind shift \"+mdd_grenade_aim;+mdd_grenade_shoot\"",
     "Look at the explosion point and fire a rocket into it at the last moment."),
  ],
  related=["mdd_grenade_chase", "mdd_grenade_jump", "mdd_grenade_shoot"])

E(name="mdd_grenade_jump", kind="cvar+button", group="grenade", default="0",
  usage=["mdd_grenade_jump <0|1>", "bind <key> +mdd_grenade_jump"],
  summary="Jumps in the last usercmd before your grenade explodes.",
  sections=[
    ("Information",
     "When active, jumps right before your grenade explodes. With mdd_grenade_shoot also active the order is jump, "
     "shot, explosion."),
    ("Timing",
     "The usercmd is timed so the SERVER runs it right before the explosion: your ping is subtracted automatically, "
     "mdd_grenade_lead (default 8 = one server frame) is subtracted on top, and mdd_grenade_jump_lead (default 24) "
     "moves only the jump earlier still. A late jump is lost (the blast has already lifted you), a late shot still "
     "fires, which is why the jump gets the extra margin. You can't jump while holding your own jump key."),
    ("Notes", GRENADE_NOTE),
  ],
  examples=[
    ("bind space +mdd_grenade_jump", "Hold space after firing a grenade at your feet: you jump just before it blows."),
    ("bind shift \"+mdd_grenade_jump;+mdd_grenade_shoot\"", "Grenade + rocket jump on one key."),
    ("mdd_grenade_jump_lead 32", "Jumps getting lost on a laggy server: jump a little earlier."),
  ],
  related=["mdd_grenade_shoot", "mdd_grenade_lead", "mdd_grenade_jump_lead", "mdd_grenade_debug"])

E(name="mdd_grenade_shoot", kind="cvar+button", group="grenade", default="0",
  usage=["mdd_grenade_shoot <0|1>", "bind <key> +mdd_grenade_shoot"],
  summary="Fires your current weapon in the last usercmd before your grenade explodes.",
  sections=[
    ("Information",
     "When active, fires whatever weapon you are holding right before your grenade explodes. With mdd_grenade_jump "
     "also active you jump first. Typical use: rocket + grenade jump."),
    ("Timing",
     "Ping is compensated automatically; mdd_grenade_lead (default 8 ms) shifts it earlier. If the weapon is still "
     "reloading at the fire time, +attack is held down until it fires (the earliest shot possible); otherwise it is a "
     "single tap."),
    ("Notes", GRENADE_NOTE),
  ],
  examples=[
    ("bind mouse2 +mdd_grenade_shoot",
     "Fire a grenade, switch to the rocket launcher, aim at your feet and hold mouse2: the rocket goes out as the "
     "grenade explodes."),
    ("bind shift \"+mdd_grenade_jump;+mdd_grenade_shoot\"", "Jump and shot together on one key."),
    ("mdd_grenade_lead 16", "Shot arriving too late: fire one server frame earlier."),
  ],
  related=["mdd_grenade_jump", "mdd_grenade_lead", "mdd_grenade_sync", "mdd_grenade_debug"])

E(name="mdd_grenade_sync", kind="cvar+button", group="grenade", default="0",
  usage=["mdd_grenade_sync <0|1>", "bind <key> +mdd_grenade_sync"],
  summary="One jump + shot timed to your grenade hitting a grenade button.",
  sections=[
    ("Information",
     "Jump + shot timed to a grenade button. A grenade button is a func_door with health: a grenade that touches it "
     "explodes on contact instead of bouncing. Typical use: prefire a grenade at the button, then tap the key (before "
     "or after the prefire). You jump just before the first grenade hits the button and your second shot is fired so "
     "that it lands at the same moment.\n\n"
     "It is mdd_grenade_jump + mdd_grenade_shoot, except that the explosion time is the predicted contact with the "
     "button rather than the 2.5 s fuse, and the shot is timed by its own predicted flight instead of a fixed lead."),
    ("Timing",
     "Jump: mdd_grenade_lead + mdd_grenade_jump_lead ms before the contact, ping compensated.\n\n"
     "Shot: fired so that it lands mdd_grenade_sync_offset ms (default 0) after the first grenade touches the button. "
     "Any weapon works: a second grenade must reach the same button (it only explodes on contact there); a rocket, "
     "plasma or bfg shot is timed by its flight to whatever it hits first; hitscan weapons fire right at the moment. "
     "If a grenade fired now would not reach the button nothing is fired and it keeps re-checking. If the weapon is "
     "still reloading at the fire time, +attack is held until it fires."),
    ("Notes",
     "The key is a latch, not a hold: tapping it arms it, it acts once on the next grenade of yours that will touch a "
     "mover, then disarms. The grenade fired by the sync shot is never itself a target. mdd_grenade_sync 1 re-arms by "
     "itself once none of your grenades are in the air.\n\n"
     "The proxymod cannot see which movers take damage, so the first mover your grenade touches is taken to be the "
     "button. If the grenade bounces off it instead, the prediction is redone from the new trajectory. "
     "mdd_grenade_debug 1 prints \"ent N touches mover M\". mdd_grenade_chase and mdd_grenade_aim target the button "
     "contact point while sync applies."),
  ],
  examples=[
    ("bind mouse4 +mdd_grenade_sync",
     "Fire a grenade at the grenade button, tap mouse4, keep looking at the button: one jump and one more grenade, "
     "both blasts together."),
    ("mdd_grenade_sync 1", "No key: every grenade you throw at a button gets the sync."),
    ("mdd_grenade_sync_offset 8", "Second blast one server frame after the first."),
  ],
  related=["mdd_grenade_sync_offset", "mdd_grenade_jump", "mdd_grenade_shoot", "mdd_grenade_debug"])

E(name="mdd_grenade_sync_offset", kind="cvar", group="grenade", default="0",
  usage=["mdd_grenade_sync_offset <ms>"],
  summary="How long after the first grenade touches the button the sync shot should land.",
  sections=[("Information",
             "mdd_grenade_sync: how many ms after the first grenade touches the button the second shot should land. "
             "Default 0 (same moment). Negative = second shot first.")],
  examples=[("mdd_grenade_sync_offset 0", "Both at the same moment (default)."),
            ("mdd_grenade_sync_offset 8", "Second shot one server frame later."),
            ("mdd_grenade_sync_offset -8", "Second shot one server frame earlier.")],
  related=["mdd_grenade_sync"])

E(name="mdd_grenade_last", kind="cvar", group="grenade", default="0",
  usage=["mdd_grenade_last <0|1>"],
  summary="With several grenades out: target the one that explodes next (0) or last (1).",
  sections=[("Information",
             "With several of your grenades alive: 0 (default) targets the grenade that explodes NEXT, 1 targets the "
             "one that explodes LAST. Affects chase, aim, jump and shoot.")],
  examples=[("mdd_grenade_last 1", "Fire three grenades, act on the last one."),
            ("bind f \"toggle mdd_grenade_last\"", "Flip between next and last with a key.")],
  related=["mdd_grenade_chase", "mdd_grenade_aim", "mdd_grenade_jump", "mdd_grenade_shoot"])

E(name="mdd_grenade_lead", kind="cvar", group="grenade", default="8",
  usage=["mdd_grenade_lead <ms>"],
  summary="How many ms before the explosion the grenade jump / shot is performed.",
  sections=[("Information",
             "Perform the grenade jump / shot this many ms earlier than the predicted explosion (default 8 = one "
             "server frame at sv_fps 125; negative is allowed). Your ping is already compensated separately, this is "
             "the fine adjustment.")],
  examples=[("mdd_grenade_lead 8", "Default: one server frame before the blast."),
            ("mdd_grenade_lead 16", "Shots arriving after the explosion: go one frame earlier."),
            ("mdd_grenade_debug 1", "Print the timing of every jump and shot while you tune it.")],
  related=["mdd_grenade_jump_lead", "mdd_grenade_jump", "mdd_grenade_shoot", "mdd_grenade_debug"])

E(name="mdd_grenade_jump_lead", kind="cvar", group="grenade", default="24",
  usage=["mdd_grenade_jump_lead <ms>"],
  summary="Extra lead for the grenade jump only.",
  sections=[("Information",
             "Extra lead for the grenade JUMP only (default 24 ms). A usercmd that reaches the server after the "
             "explosion still fires a shot, but a jump is lost because the blast has already lifted you, so the jump "
             "is biased early while the shot stays tight. Raise it if jumps get lost on a laggy server.")],
  examples=[("mdd_grenade_jump_lead 24", "Default."),
            ("mdd_grenade_jump_lead 40", "Unstable ping: give the jump more margin.")],
  related=["mdd_grenade_lead", "mdd_grenade_jump"])

E(name="mdd_grenade_debug", kind="cvar", group="grenade", default="0",
  usage=["mdd_grenade_debug <0|1|2>"],
  summary="Console output for the grenade tools.",
  sections=[("Information",
             "1: prints when a grenade starts being tracked, which mover it will touch, and when the jump / shot is "
             "pressed, with cmd time, explosion time, ping, lead and frame step. Use it to tune mdd_grenade_lead.\n\n"
             "2: also prints why a sync shot is being held back.")],
  examples=[("mdd_grenade_debug 1", "Watch the timing lines while tuning the leads."),
            ("mdd_grenade_debug 2; condump grenade", "Capture everything about a sync that didn't fire.")],
  related=["mdd_grenade_lead", "mdd_grenade_sync"])

# --------------------------------------------------------------------------------------------- rocket
E(name="mdd_jumpshoot", kind="button", group="rocket",
  usage=["bind <key> +mdd_jumpshoot"],
  summary="Jump and fire as soon as you are on the ground with the weapon ready; fires off jump pads too.",
  sections=[
    ("Information",
     "While held: as soon as you are on the ground and your weapon is ready, it jumps and fires - what "
     "bind x \"+moveup;+attack\" does, but it waits for the ground and the reload for you and spreads the key events "
     "like a human. Rocket jumps, plasma hops, P-overbounces. It re-arms every time you land again while the key "
     "stays held, so holding it chains plasma hops. If the jump doesn't take (e.g. you are holding your own jump key) "
     "it retries after 150 ms."),
    ("Timing",
     "The four key events go out as +moveup, then +attack a random mdd_input_stagger_min..max ms later, then -moveup, "
     "then -attack a random stagger after it. The holds are random too and no pattern repeats within the last 256 "
     "jump-shots. No two automated key events are ever in the same usercmd. mdd_jumpshoot_debug 1 prints the rolled "
     "gaps and the real usercmd times of all four events."),
    ("Jump pads",
     "When you are about to hit a pad that sends you up, it fires without a jump. It predicts when you enter the pad "
     "and when a rocket fired now would hit next to it, and fires so the rocket impact lands mdd_jumpshoot_pad_delay ms "
     "relative to the touch (negative = before it). Both times come from your real velocity against the real trigger "
     "brush, so the value carries over between pads and approach speeds. If no such shot is possible (not looking at "
     "the pad) it fires in the usercmd right after the launch. mdd_rocket_debug 1 prints the peak upward speed after "
     "every pad launch."),
    ("Notes", BUTTON_NOTE),
  ],
  examples=[
    ("bind mouse2 +mdd_jumpshoot", "Hold mouse2 with the rocket launcher, looking down: a rocket jump the moment you can."),
    ("bind mouse2 +mdd_jumpshoot", "Hold it with the plasma gun against a wall to chain plasma hops."),
    ("mdd_jumpshoot_pad_delay -8", "Falling onto a jump pad: have the rocket land one usercmd before you touch it."),
    ("mdd_jumpshoot_debug 1", "Check the randomized key timing of every jump-shot."),
  ],
  related=["mdd_jumpshoot_pad_delay", "mdd_jumpshoot_debug", "mdd_input_stagger_min", "mdd_jumpshoot_overbounce"])

E(name="mdd_jumpshoot_pad_delay", kind="cvar", group="rocket", default="8",
  usage=["mdd_jumpshoot_pad_delay <ms>"],
  summary="Where the rocket impact should land relative to touching a jump pad.",
  sections=[("Information",
             "+mdd_jumpshoot on jump pads: the rocket impact is timed to land this many ms after the predicted touch "
             "of the pad's trigger; negative values put it before the touch. The touch time (your box against the "
             "trigger brush, with your real velocity and gravity) and the rocket's flight are both predicted every "
             "frame, so one value works across pads and approach speeds. Timing is in 8 ms usercmd steps."),
            ("Notes",
             "-8 has given the best height in testing. mdd_rocket_debug 1 prints \"peak upward speed after the pad "
             "launch\" so you can compare values.")],
  examples=[("mdd_jumpshoot_pad_delay -8", "Rocket lands one usercmd before the touch (best height so far)."),
            ("mdd_jumpshoot_pad_delay 8", "Default: one usercmd after the touch."),
            ("mdd_rocket_debug 1", "Print the peak upward speed after each pad launch to compare settings.")],
  related=["mdd_jumpshoot", "mdd_rocket_debug"])

E(name="mdd_jumpshoot_debug", kind="cvar", group="rocket", default="0",
  usage=["mdd_jumpshoot_debug <0|1>"],
  summary="Prints the real key timing of every ground jump-shot.",
  sections=[("Information",
             "+mdd_jumpshoot ground jump-shots: prints the gap that was rolled and, once both keys are back up, what "
             "was actually sent: the usercmd times of +moveup, +attack, -moveup, -attack, how long each key was held, "
             "the gap between the two presses and the gap between the two releases. Use it to confirm the stagger and "
             "randomization for a demo. Pad shots are reported by mdd_rocket_debug.")],
  examples=[("mdd_jumpshoot_debug 1", "Hold +mdd_jumpshoot for a while and read the [input] lines."),
            ("mdd_input_stagger_min 8; mdd_input_stagger_max 16; mdd_jumpshoot_debug 1",
             "Narrow the stagger and confirm the holds really stay within one or two usercmds.")],
  related=["mdd_jumpshoot", "mdd_input_debug", "mdd_input_stagger_min"])

E(name="mdd_rocketsync", kind="button", group="rocket",
  usage=["bind <key> +mdd_rocketsync"],
  summary="Jump + shot timed to your next rocket hitting the world.",
  sections=[
    ("Information",
     "While held: times a jump + shot so the shot is the last usercmd before YOUR NEXT ROCKET hits the world (floor "
     "or wall), with the jump before it. Same timing model as the grenade tools: ping compensated, "
     "mdd_rocketsync_lead (default 8) and mdd_rocketsync_jump_lead (default 24).\n\n"
     "Typical use: prefire rockets down a drop, land, hold this: you jump and fire right as they hit."),
    ("Notes", BUTTON_NOTE),
  ],
  examples=[
    ("bind mouse4 +mdd_rocketsync", "Prefire a rocket down a shaft, fall after it, hold mouse4 before landing."),
    ("bind shift \"+mdd_rocketstack;+mdd_rocketsync\"",
     "Stack a rocket on the way down and sync the jump + shot at the bottom with one key."),
    ("mdd_rocketsync_jump_lead 32", "Jump getting lost: give it more lead."),
  ],
  related=["mdd_rocketsync_lead", "mdd_rocketsync_jump_lead", "mdd_rocketstack", "mdd_rocket_debug"])

E(name="mdd_rocketsync_lead", kind="cvar", group="rocket", default="8",
  usage=["mdd_rocketsync_lead <ms>"],
  summary="How many ms before the rocket impact the sync shot is fired.",
  sections=[("Information",
             "Perform the +mdd_rocketsync shot this many ms before the rocket impact (default 8). Ping is compensated "
             "separately.")],
  examples=[("mdd_rocketsync_lead 8", "Default."), ("mdd_rocketsync_lead 16", "Shot arriving late: one frame earlier.")],
  related=["mdd_rocketsync", "mdd_rocketsync_jump_lead"])

E(name="mdd_rocketsync_jump_lead", kind="cvar", group="rocket", default="24",
  usage=["mdd_rocketsync_jump_lead <ms>"],
  summary="Extra lead for the rocket-sync jump only.",
  sections=[("Information",
             "Extra lead for the +mdd_rocketsync JUMP only (default 24), same reasoning as mdd_grenade_jump_lead: a "
             "late jump is lost, a late shot still fires.")],
  examples=[("mdd_rocketsync_jump_lead 24", "Default."), ("mdd_rocketsync_jump_lead 40", "More margin on a laggy server.")],
  related=["mdd_rocketsync", "mdd_rocketsync_lead"])

E(name="mdd_rocketstack", kind="button", group="rocket",
  usage=["bind <key> +mdd_rocketstack"],
  summary="Fires a rocket at the moment it would explode together with one already in flight.",
  sections=[
    ("Information",
     "While held, with the rocket launcher out and one of your rockets still in flight: every frame the proxymod "
     "predicts where and when a rocket fired RIGHT NOW would hit, and fires at the moment that impact time equals the "
     "existing rocket's impact time, so both explode together. On a fall that moment is when you pass the rocket. If "
     "you are slower than the rocket (900 ups) the moment never comes and nothing happens."),
    ("Tuning", "mdd_rocketstack_offset (ms, default 0) shifts the moment; mdd_rocket_debug 1 prints the numbers."),
    ("Notes", BUTTON_NOTE),
  ],
  examples=[
    ("bind mouse5 +mdd_rocketstack",
     "Prefire two rockets down a drop, fall past them with mouse5 held: a third is stacked onto the first one you reach."),
    ("bind shift \"+mdd_rocketstack;+mdd_rocketsync\"", "Stack on the way down, then jump + shoot as they land."),
  ],
  related=["mdd_rocketstack_offset", "mdd_rocketsync", "mdd_rocket_debug"])

E(name="mdd_rocketstack_offset", kind="cvar", group="rocket", default="0",
  usage=["mdd_rocketstack_offset <ms>"],
  summary="Shifts the rocket-stack firing moment.",
  sections=[("Information", "Shift the +mdd_rocketstack firing moment (default 0; positive fires later).")],
  examples=[("mdd_rocketstack_offset 0", "Default: impacts at the same time."),
            ("mdd_rocketstack_offset 8", "Stacked rocket one usercmd later.")],
  related=["mdd_rocketstack"])

E(name="mdd_rocket_debug", kind="cvar", group="rocket", default="0",
  usage=["mdd_rocket_debug <0|1|2>"],
  summary="Console output for jumpshoot, rocketsync and rocketstack.",
  sections=[("Information",
             "1: timing output for +mdd_jumpshoot, +mdd_rocketsync and +mdd_rocketstack: rocket tracking, impact "
             "times, when keys were pressed, and the peak upward speed after every jump-pad launch.\n\n"
             "2: also dumps the jump-pad entity that was touched.")],
  examples=[("mdd_rocket_debug 1", "Compare peak upward speed between mdd_jumpshoot_pad_delay values."),
            ("mdd_rocket_debug 1", "See when +mdd_rocketsync pressed jump and attack against the impact time.")],
  related=["mdd_jumpshoot", "mdd_rocketsync", "mdd_rocketstack", "mdd_jumpshoot_pad_delay"])

# --------------------------------------------------------------------------------------------- rjob
E(name="mdd_jumpshoot_overbounce", kind="button", group="rjob",
  usage=["bind <key> +mdd_jumpshoot_overbounce"],
  summary="One jump + shot that lands as an overbounce on the floor under your crosshair.",
  sections=[
    ("Information",
     "One jump + shot per key press, with the rocket launcher, the plasma gun or the BFG. Point the crosshair at the "
     "floor you want to overbounce on - the one you stand on or one at another height, such as the floor below a "
     "ledge - and press the key while on the ground with the weapon ready.\n\n"
     "Where you look only says which floor is meant. The aim of the shot is worked out: the view is turned there, "
     "the jump and the shot go out through the usual randomized input layer, and the view is turned back to where "
     "you had it. If the crosshair is not on a flat floor (a wall, a slope, the sky) the floor you stand on is "
     "taken."),
    ("How it chooses",
     "First the aim. For the floor you stand on that is as straight down as the engine lets a view look (87.89 "
     "degrees), the highest jump there is. For a floor at another height a scan over the pitch finds the shot that "
     "lands on it hardest: first with your yaw left alone, which is enough when you are already moving toward it, "
     "then looking away from it so that the blast pushes you toward it.\n\n"
     "Then the overbounce. Only about one landing in twenty ends inside the 0.25 unit ground trace, so around that "
     "aim it tries every jump-to-shot delay, the pitch up to mdd_jumpshoot_overbounce_nudge degrees either way and, "
     "when you stand still, the yaw as well, in steps that move the blast by about a unit. It works outward and "
     "takes the hardest landing in the first ring that holds an overbounce on the floor meant. If you are moving, "
     "only the pitch is varied: a changing yaw would change where your movement keys take you.\n\n"
     "Every candidate is simulated against the real map the way the server runs it: jump, muzzle point, 50 ms "
     "prestep, the missile's speed, its impact, splash damage and radius of the weapon held (rocket and BFG 100 / "
     "120, plasma 15 / 20), knockback in whole points, velocity snapped every pmove, free fall until the landing. "
     "If nothing overbounces, the best plain jump at the aim is done; a line says so only with the debug cvar on."),
    ("Moving",
     "You don't have to stand still: the jump can only go out a few frames after the key press, so the plan is made "
     "for where you will be by then (sliding to a stop or running on flat ground is carried forward pmove by pmove) "
     "and checked against where you really are in the frame the jump is sent. If that check fails it searches "
     "again, up to three times. While the view is turned your movement keys act along the turned view."),
    ("Debug",
     "With mdd_jumpshoot_overbounce_debug 1 every use prints the aim, the chosen candidate and the checks against "
     "the server: how many pmoves after the jump the shot went out, which usercmd the blast followed, the blast "
     "point and knockback, the velocity after the blast (MATCH / MISMATCH) and the landing, ending in one RESULT "
     "line. The same plus full detail is appended to jsob.log in the mod folder."),
    ("Limits",
     "VQ3 physics, com_maxfps 125, pmove_fixed 1 / pmove_msec 8 (or g_synchronousClients 1). The jump is held back a "
     "frame or two until the shot can go out with a usercmd that ends exactly on the planned slot.\n\n"
     "The blast timing is certain when the missile lands within its 50 ms prestep of the muzzle: 45 units for a "
     "rocket (pitch about 60 and steeper), 100 for plasma and the BFG. Those candidates are preferred; shallower "
     "rocket shots are marked \"timing depends on the frame phase\" and can miss more often.\n\n"
     "The plasma gun pushes with at most 75 ups, so it reaches a floor at another height only if you are already "
     "moving there. Floors have to be flat. Don't move the mouse between the key press and the shot. Only normal "
     "overbounces are targeted, not sticky ones. Movers are not simulated. Online the server timing can shift by a "
     "usercmd, which misses."),
  ],
  examples=[
    ("bind mouse4 +mdd_jumpshoot_overbounce", "Stand on a floor with the rocket launcher, tap mouse4: the highest jump that lands as an overbounce."),
    ("bind mouse4 +mdd_jumpshoot_overbounce", "At a ledge, look down at the floor below and tap mouse4: you are pushed off and overbounce down there."),
    ("mdd_jumpshoot_overbounce_nudge 5", "Stay closer to the ideal aim, at the price of finding an overbounce less often."),
    ("bind mouse4 \"+mdd_jumpshoot_overbounce\"; bind space +mdd_overbounce_jump",
     "Land the overbounce, then hold space to jump out of it on the first possible usercmd."),
    ("mdd_jumpshoot_overbounce_debug 1", "See the RESULT line and write jsob.log."),
  ],
  related=["mdd_jumpshoot_overbounce_nudge", "mdd_jumpshoot_overbounce_delay_max",
           "mdd_jumpshoot_overbounce_explode_offset", "mdd_jumpshoot_overbounce_debug", "mdd_overbounce_jump",
           "mdd_overbounce_jumpshoot"])

E(name="mdd_jumpshoot_overbounce_nudge", kind="cvar", group="rjob", default="15",
  usage=["mdd_jumpshoot_overbounce_nudge <degrees>"],
  summary="How far from the ideal aim the search for an overbounce may go.",
  sections=[("Information",
             "+mdd_jumpshoot_overbounce: how many degrees of pitch around the aim it works out are searched for an "
             "overbounce. Default 15. The search goes outward and stops at the first ring with an overbounce, so a "
             "large value costs nothing when one is found close by; it only allows a softer landing when there is "
             "none. Straight down the blast stays under your feet for about 15 degrees and every ring there "
             "differs only a little, which is why the default is that wide. 0 = the aim exactly, only the "
             "jump-to-shot delay is varied (an overbounce is then found about a third of the time)."),
            ("Notes", RJOB_NOTE)],
  examples=[("mdd_jumpshoot_overbounce_nudge 15", "Default."),
            ("mdd_jumpshoot_overbounce_nudge 5", "Closer to the ideal jump, fewer overbounces."),
            ("mdd_jumpshoot_overbounce_nudge 0", "The aim exactly.")],
  related=["mdd_jumpshoot_overbounce", "mdd_jumpshoot_overbounce_delay_max"])

E(name="mdd_jumpshoot_overbounce_delay_max", kind="cvar", group="rjob", default="6",
  usage=["mdd_jumpshoot_overbounce_delay_max <1..12>"],
  summary="Longest jump-to-shot delay tried, in pmove slots.",
  sections=[("Information",
             "+mdd_jumpshoot_overbounce: the longest jump-to-shot delay tried, in pmove slots (8 ms each). Default 6. "
             "Longer delays give more candidates but lower jumps."),
            ("Notes", RJOB_NOTE)],
  examples=[("mdd_jumpshoot_overbounce_delay_max 6", "Default."),
            ("mdd_jumpshoot_overbounce_delay_max 12", "More candidates when nothing is reachable, at the cost of height.")],
  related=["mdd_jumpshoot_overbounce", "mdd_jumpshoot_overbounce_nudge"])

E(name="mdd_jumpshoot_overbounce_explode_offset", kind="cvar", group="rjob", default="0",
  usage=["mdd_jumpshoot_overbounce_explode_offset <usercmds>"],
  summary="Calibration: shifts which usercmd the blast is assumed to follow for far-landing missiles.",
  sections=[("Information",
             "+mdd_jumpshoot_overbounce: shifts which of your usercmds the blast is assumed to follow when the missile "
             "lands beyond its first step. Default 0. Only for calibration: leave it alone unless the debug output "
             "shows \"blast seen after cmd N (planned M)\" consistently one off in the same direction."),
            ("Notes", RJOB_NOTE)],
  examples=[("mdd_jumpshoot_overbounce_explode_offset 0", "Default."),
            ("mdd_jumpshoot_overbounce_explode_offset 1", "Debug shows the blast always one usercmd later than planned."),
            ("mdd_jumpshoot_overbounce_explode_offset -1", "Debug shows it always one usercmd earlier.")],
  related=["mdd_jumpshoot_overbounce", "mdd_jumpshoot_overbounce_debug"])

E(name="mdd_jumpshoot_overbounce_debug", kind="cvar", group="rjob", default="0",
  usage=["mdd_jumpshoot_overbounce_debug <0|1>"],
  summary="Console checks, RESULT line and jsob.log for every use.",
  sections=[("Information",
             "+mdd_jumpshoot_overbounce: 1 prints the aim, the chosen candidate, the checks against the server and a "
             "RESULT line for every use, and appends the full detail to jsob.log in the mod folder: the starting "
             "state and cvars, the floor meant, every usercmd sent (time, pmove slot, keys, view), the frames around "
             "the jump, and every server playerstate of the whole flight next to the predicted one. With 0 the only "
             "lines it ever prints are the ones that say why nothing was done."),
            ("Notes", RJOB_NOTE)],
  examples=[("mdd_jumpshoot_overbounce_debug 1", "Turn it on, use the key a few times, read the RESULT lines."),
            ("mdd_jumpshoot_overbounce_debug 0", "Off again: no log file.")],
  related=["mdd_jumpshoot_overbounce", "mdd_jumpshoot_overbounce_explode_offset"])

# --------------------------------------------------------------------------------------------- overbounce
E(name="mdd_overbounce_jump", kind="button", group="overbounce",
  usage=["bind <key> +mdd_overbounce_jump"],
  summary="Jumps on the first usercmd after an overbounce landing gave you its speed.",
  sections=[
    ("Information",
     "While held: if you land with an overbounce, jumps in the usercmd right after the one that converted your fall "
     "speed into overbounce speed. Jumping any earlier would cancel the overbounce, so this is the earliest possible "
     "overbounce jump."),
    ("How it decides",
     "An overbounce landing is detected from the predicted player state: grounded while the z velocity is still "
     "negative and still decreasing (a normal or slope landing always raises it). How fast the fall has to be is "
     "set by mdd_overbounce_min_fall, so small overbounces off a low step count too. The next time the "
     "velocity changes the overbounce has happened and jump is pressed. With pmove_fixed that in-between state "
     "is sometimes never visible (both steps run inside one usercmd); then the overbounce is recognised "
     "afterwards, from the fall speed having turned into the same speed along the floor. That only works for an "
     "overbounce worth 60 ups or more: a smaller one that arrives this way can't be told from a normal landing and "
     "gets no jump.\n\n"
     "The faster the fall and the slower you move sideways, the more upward speed the overbounce leaves (0.001 x "
     "fall speed squared / horizontal speed). Above 10 ups the engine takes you off the ground for a short hop "
     "before you can jump. The jump key is pressed during that hop and held until the landing jumps, however "
     "long the hop is (up to 5 s).\n\n"
     "The key stays down until the engine has jumped, so the press can't be lost. Only horizontal (go) "
     "overbounces get a jump; a vertical one launches you anyway. mdd_overbounce_debug 1 prints what it saw."),
    ("Notes", BUTTON_NOTE),
  ],
  examples=[
    ("bind space +mdd_overbounce_jump", "Walk off a ledge at an overbounce height holding space: you jump with the full speed."),
    ("bind space \"+mdd_overbounce_jump;+mdd_autojump\"", "Overbounce jump when there is one, a normal landing jump otherwise."),
    ("mdd_overbounce_debug 1", "See whether a landing was recognised as an overbounce."),
  ],
  related=["mdd_overbounce_shoot", "mdd_overbounce_jumpshoot", "mdd_overbounce_zero", "mdd_overbounce_min_fall",
           "mdd_overbounce_debug", "mdd_autojump",
           "mdd_jumpshoot_overbounce"])

E(name="mdd_overbounce_shoot", kind="button", group="overbounce",
  usage=["bind <key> +mdd_overbounce_shoot"],
  summary="Fires your weapon the moment an overbounce landing has given you its speed, without jumping.",
  sections=[
    ("Information",
     "While held: if you land with an overbounce, fires the weapon you hold as soon as the fall speed has been "
     "converted, on the same detection +mdd_overbounce_jump uses. No jump. If the weapon is still reloading the "
     "shot waits for it, up to 300 ms; beyond that there is none.\n\n"
     "Held together with +mdd_overbounce_jump it behaves like +mdd_overbounce_jumpshoot."),
    ("Notes", BUTTON_NOTE),
  ],
  examples=[("bind mouse5 +mdd_overbounce_shoot", "Hold mouse5 into an overbounce landing: the shot goes off with it."),
            ("mdd_overbounce_debug 1", "See when the shot was sent, or why not.")],
  related=["mdd_overbounce_jumpshoot", "mdd_overbounce_jump", "mdd_overbounce_min_fall", "mdd_overbounce_debug"])

E(name="mdd_overbounce_jumpshoot", kind="button", group="overbounce",
  usage=["bind <key> +mdd_overbounce_jumpshoot"],
  summary="Jumps with an overbounce and fires right after the jump: a jump-shot out of the overbounce.",
  sections=[
    ("Information",
     "While held: if you land with an overbounce, jumps on the first usercmd that keeps its speed, exactly as "
     "+mdd_overbounce_jump does, and fires the weapon you hold as soon as that jump has been seen. Works with "
     "whatever you hold: rocket, grenade, plasma.\n\n"
     "The shot is never in the usercmd of the jump: it follows the jump by a usercmd or two, and the releases are "
     "staggered by the input layer like every other automated jump + shot. If the overbounce leaves you hopping, "
     "the jump waits for the landing and the shot waits for the jump. A weapon that is still reloading delays the "
     "shot by up to 300 ms."),
    ("Notes", BUTTON_NOTE),
  ],
  examples=[("bind mouse5 +mdd_overbounce_jumpshoot", "Hold mouse5 into an overbounce landing with the rocket launcher, looking at the floor."),
            ("bind mouse4 +mdd_jumpshoot_overbounce; bind mouse5 +mdd_overbounce_jumpshoot",
             "Tap mouse4 for a jump that lands as an overbounce, hold mouse5 to jump-shot out of it.")],
  related=["mdd_overbounce_shoot", "mdd_overbounce_jump", "mdd_jumpshoot", "mdd_jumpshoot_overbounce",
           "mdd_overbounce_debug"])

E(name="mdd_overbounce_zero", kind="button", group="overbounce",
  usage=["bind <key> +mdd_overbounce_zero"],
  summary="Brings your horizontal velocity to exactly 0 in the air, for a vertical overbounce.",
  sections=[
    ("Information",
     "While held in the air: uses the movement keys to bring your horizontal velocity to EXACTLY 0 so the landing is "
     "a vertical overbounce. A vertical overbounce needs horizontal speed below 1 at the overbounce frame.\n\n"
     "How fast that goes is the engine's doing. On VQ3 the air acceleration is 2.56 ups per pmove whatever you "
     "press, so losing 400 ups takes at least 156 pmoves, 1.25 seconds; the keys chosen get within about a tenth "
     "of that. On CPM a strafe key alone brakes at 16.8 ups per pmove and back / forward at 6.4.\n\n"
     "mdd_overbounce_zero_fast picks how the keys are chosen."),
    ("Notes", BUTTON_NOTE),
  ],
  examples=[
    ("bind mouse5 +mdd_overbounce_zero", "Fall from an overbounce height holding mouse5 to bounce straight back up."),
    ("bind mouse5 \"+mdd_overbounce_zero\"", "After a straight-down +mdd_jumpshoot_overbounce, hold it during the fall to keep the bounce vertical."),
  ],
  related=["mdd_overbounce_zero_fast", "mdd_overbounce_jump", "mdd_overbounce_zwob", "mdd_overbounce_debug"])

E(name="mdd_overbounce_zero_fast", kind="cvar", group="overbounce", default="1",
  usage=["mdd_overbounce_zero_fast <0|1>"],
  summary="How +mdd_overbounce_zero picks its keys: 1 tries every combination, 0 is the earlier fixed rules.",
  sections=[("Information",
             "1 (default): every frame one pmove of every key combination is worked out the way the engine does "
             "it. Far from 0 the combination that leaves the least speed is held; close to 0 the shortest sequence "
             "that ends on exactly 0 is searched, over running, walking and ducking, taking into account whether "
             "the next usercmd runs no, one or two pmoves (pmove_fixed).\n\n"
             "0: the earlier rules - the key direction nearest to straight against your velocity, walking for the "
             "last units.\n\n"
             "On VQ3 the two take about the same time, both close to the engine's limit of 2.56 ups per pmove; "
             "there is nothing left to gain there. The difference is on CPM, where 1 uses a strafe key alone "
             "whenever that brakes harder and finds an exact way onto 0, which the fixed rules mostly do not."),
            ],
  examples=[("mdd_overbounce_zero_fast 1", "Default."),
            ("mdd_overbounce_zero_fast 0", "The earlier behaviour, for comparison.")],
  related=["mdd_overbounce_zero"])

E(name="mdd_overbounce_debug", kind="cvar", group="overbounce", default="0",
  usage=["mdd_overbounce_debug <0|1|2>"],
  summary="Console output for the overbounce buttons.",
  sections=[("Information",
             "Console output for +mdd_overbounce_jump.\n\n"
             "1: pending overbounce, overbounce speed, when the jump was pressed or why not.\n"
             "2: also one line for every landing with the velocity before and after it, overbounce or not. If "
             "nothing but these lines shows up, the landing was not an overbounce.")],
  examples=[("mdd_overbounce_debug 1", "Check why an overbounce jump didn't happen."),
            ("mdd_overbounce_debug 2", "See every landing, to tell 'no overbounce happened' from 'it was missed'.")],
  related=["mdd_overbounce_jump", "mdd_overbounce_min_fall", "mdd_overbounce_zero"])

E(name="mdd_overbounce_zwob", kind="button", group="overbounce",
  usage=["bind <key> +mdd_overbounce_zwob"],
  summary="Diagonal overbounce out of a fall: launches you up and forward at the full fall speed.",
  sections=[
    ("Information",
     "Hold it during a fall onto an overbounce height. First it brings your horizontal speed to exactly 0, the way "
     "+mdd_overbounce_zero does. Then it holds +strafe and moves the mouse forward by the same few counts every "
     "frame until you land, so the usercmd in which the overbounce happens carries a very small forwardmove. The "
     "overbounce turns that into a launch at the full fall speed, up and toward where you are looking. It does "
     "nothing more until you let go of the key.\n\n"
     "mdd_overbounce_zwob_strength picks the forwardmove, and with it how steep the launch is."),
    ("Why the mouse",
     "The overbounce launches along (h, 0.001 x fall speed), where h is the horizontal speed that one usercmd adds: "
     "0.2016 x forwardmove on VQ3, 0.3024 on CPM. A forwardmove of 0 is the vertical overbounce. Keys can't make a "
     "forwardmove below 8, and the launches steeper than that need 1 to 4. With +strafe held the engine turns mouse "
     "movement into forwardmove (m_forward x sensitivity x counts), which can be that small.\n\n"
     "A cgame has no way to move the mouse through the engine, so this button moves the real Windows mouse. That "
     "makes it the one button that does not go through the engine's own commands, and it only works on Windows with "
     "raw mouse input (in_mouse 1). It works out the counts from sensitivity, m_forward and the zoom, and needs "
     "cl_mouseAccel 0. Some combinations of sensitivity and m_forward can't make every strength; it then uses the "
     "closest one and says so."),
    ("Notes",
     "Keep your hand off the mouse while it is held: your own movement is added to what it sends, forward and "
     "sideways, and changes the launch. You can't turn while it holds +strafe either.\n\n"
     "mdd_overbounce_debug 1 prints the counts it sends, and after the landing the launch speed and angle together "
     "with the forwardmove of the last usercmds, which shows whether the mouse movement arrived as intended."),
  ],
  examples=[
    ("bind mouse5 +mdd_overbounce_zwob", "Fall onto an overbounce height holding mouse5: you are launched up and forward."),
    ("mdd_overbounce_zwob_strength 1; bind mouse5 +mdd_overbounce_zwob", "The steepest launch."),
    ("mdd_overbounce_debug 1", "See what was sent and what the usercmds carried."),
  ],
  related=["mdd_overbounce_zwob_strength", "mdd_overbounce_zero", "mdd_overbounce_jump", "mdd_overbounce_debug"])

E(name="mdd_overbounce_zwob_strength", kind="cvar", group="overbounce", default="2",
  usage=["mdd_overbounce_zwob_strength <1-24>"],
  summary="The forwardmove +mdd_overbounce_zwob puts into the overbounce: lower launches steeper.",
  sections=[("Information",
             "The forwardmove (1 to 24) of the usercmd that converts the overbounce. It adds 0.2016 ups of "
             "horizontal speed per unit on VQ3 and 0.3024 on CPM, so 1 to 4 on VQ3 (1 to 3 on CPM) are the values "
             "below 1 ups. The launch angle above the floor is atan(0.001 x fall speed / that speed):\n\n"
             "VQ3, fall speed 500:  1 = 68 deg, 2 = 51, 3 = 40, 4 = 32, 8 = 17\n"
             "VQ3, fall speed 1000: 1 = 79 deg, 2 = 68, 3 = 59, 4 = 51, 8 = 32\n"
             "CPM, fall speed 1000: 1 = 73 deg, 2 = 59, 3 = 48, 4 = 40, 8 = 22\n\n"
             "24 is the limit because above it the forwardmove would move you during the fall: up to there the air "
             "acceleration of one step is under half a unit and is rounded away.")],
  examples=[("mdd_overbounce_zwob_strength 1", "Steepest."),
            ("mdd_overbounce_zwob_strength 4", "The flattest launch that still has under 1 ups on VQ3.")],
  related=["mdd_overbounce_zwob", "mdd_overbounce_debug"])

E(name="mdd_overbounce_min_fall", kind="cvar", group="overbounce", default="20",
  usage=["mdd_overbounce_min_fall <ups>"],
  summary="Slowest fall that +mdd_overbounce_jump treats as an overbounce landing.",
  sections=[("Information",
             "The downward speed, in ups, a landing needs before +mdd_overbounce_jump counts it as an overbounce. "
             "Low values catch the small overbounces you get off low steps, several in a row; an overbounce turns "
             "the fall speed into horizontal speed, so a small one adds little but they add up.\n\n"
             "Raise it if the key jumps where you don't want it to, such as when you drop onto a downward slope "
             "while moving down along it, which can look like the start of an overbounce. It was a fixed 200 before "
             "this variable existed. Values below 1 count as 1.")],
  examples=[("mdd_overbounce_min_fall 20", "The default: nearly every overbounce gets its jump."),
            ("mdd_overbounce_min_fall 200", "Only overbounces from a real fall, as it used to be.")],
  related=["mdd_overbounce_jump", "mdd_overbounce_debug"])

E(name="mdd_autojump", kind="button", group="overbounce",
  usage=["bind <key> +mdd_autojump"],
  summary="Presses jump every time you land, in the landing usercmd itself.",
  sections=[
    ("Information",
     "While held, presses jump every time you are on the ground or about to land, so the jump goes out in the landing "
     "usercmd itself (what a frame-perfect manual jump does). Works in VQ3, where holding your own jump key does "
     "nothing, and in CPM."),
    ("Timing",
     "The jump key goes down a little before the landing (at least two usercmds, or half the rolled hold) and "
     "stays down until the engine has actually jumped; it does not have to hit one exact usercmd. That is what "
     "makes it reliable next to ledges and walls, where the real move slides or steps and lands a usercmd "
     "earlier or later than a straight line predicts, and with pmove_fixed, where one usercmd in three runs no "
     "pmove at all and a key that is only down for that one is never seen. Each press is down for a random "
     "mdd_autojump_stagger_min..mdd_autojump_stagger_max ms in total (default 8..64), longer if the jump takes "
     "longer to come. If no jump comes within 300 ms (right after spawning the engine refuses jumps until attack "
     "is released) the key is let go and pressed again.\n\n"
     "If you are hovering a fraction above walkable ground without being grounded (sticky overbounce) the key is "
     "held until one lands. With the Flight powerup, as a free spectator, in noclip or while swimming (in water, lava or "
     "slime from the waist up) it simply holds jump down for as long as the key and that state last, so you "
     "rise. With only your feet in the water the normal landing jump applies.\n\n"
     "Together with +mdd_overbounce_jump on the same key, nothing is pressed ahead of a landing (a jump key that "
     "is down when an overbounce lands cancels it): normal landings are then jumped one usercmd after touching "
     "down, overbounce landings by +mdd_overbounce_jump."),
    ("Notes",
     "mdd_autojump_debug 1 prints every press and, once released, the exact usercmd times. Movers (func_plat etc.) "
     "are not part of the landing prediction: on those the jump goes out one usercmd after landing.\n\n" + BUTTON_NOTE),
  ],
  examples=[
    ("bind space +mdd_autojump", "Hold space to bunny-hop: every landing is jumped on its own usercmd."),
    ("bind space \"+mdd_overbounce_jump;+mdd_autojump\"", "Also catch overbounce landings."),
    ("mdd_autojump_stagger_min 16; mdd_autojump_stagger_max 48", "Keep the jump key down 2-6 usercmds per press."),
    ("bind space +mdd_autojump", "In spectator, noclip or water the same key takes you up."),
  ],
  related=["mdd_autojump_stagger_min", "mdd_autojump_stagger_max", "mdd_autojump_debug", "mdd_overbounce_jump"])

E(name="mdd_autojump_stagger_min", kind="cvar", group="overbounce", default="8",
  usage=["mdd_autojump_stagger_min <ms>", "mdd_autojump_stagger_max <ms>"],
  summary="Shortest hold of an autojump press.",
  sections=[("Information",
             "+mdd_autojump: the hold time of every jump press is drawn at random from "
             "mdd_autojump_stagger_min..mdd_autojump_stagger_max ms. Defaults 8 and 64. The hold is extended if needed "
             "so the key is still down in the landing usercmd.")],
  examples=[("mdd_autojump_stagger_min 8; mdd_autojump_stagger_max 64", "Defaults: 1 to 8 usercmds."),
            ("mdd_autojump_stagger_min 24; mdd_autojump_stagger_max 24", "Always exactly three usercmds (no randomization)."),
            ("mdd_autojump_debug 1", "Print the rolled and the real hold of every press.")],
  related=["mdd_autojump_stagger_max", "mdd_autojump", "mdd_autojump_debug"])

E(name="mdd_autojump_stagger_max", kind="cvar", group="overbounce", default="64",
  usage=["mdd_autojump_stagger_min <ms>", "mdd_autojump_stagger_max <ms>"],
  summary="Longest hold of an autojump press.",
  sections=[("Information",
             "+mdd_autojump: the hold time of every jump press is drawn at random from "
             "mdd_autojump_stagger_min..mdd_autojump_stagger_max ms. Defaults 8 and 64. The hold is extended if needed "
             "so the key is still down in the landing usercmd.")],
  examples=[("mdd_autojump_stagger_max 64", "Default."),
            ("mdd_autojump_stagger_max 32", "Shorter taps: at most four usercmds.")],
  related=["mdd_autojump_stagger_min", "mdd_autojump", "mdd_autojump_debug"])

E(name="mdd_autojump_debug", kind="cvar", group="overbounce", default="0",
  usage=["mdd_autojump_debug <0|1>"],
  summary="Prints every autojump press and its real hold.",
  sections=[("Information",
             "+mdd_autojump: prints every jump press (grounded, hovering just above the ground, or predicted landing; "
             "fall speed; rolled hold) and, after the release, the usercmd times of +moveup / -moveup and the real "
             "hold length. Also prints retries and the spectator / noclip / flight hold.")],
  examples=[("mdd_autojump_debug 1", "Check the randomization, or why a jump was retried.")],
  related=["mdd_autojump"])

# --------------------------------------------------------------------------------------------- replay
E(name="mdd_replay_record", kind="command", group="replay",
  usage=["mdd_replay_record <name>"],
  summary="Records your input into a replay, starting from a saved position.",
  sections=[
    ("Information",
     "Starts recording your input into replay <name>. First it runs defrag's \"set saveposname <name>; savepos\" and "
     "stores the resulting start position in the replay, so mdd_replay_start can put you back there; your own "
     "saveposname is restored afterwards. savepos itself needs no cheats. Stand still when you start for an exact "
     "playback; stop with mdd_replay_stoprecord.\n\n"
     "Name: any printable characters except spaces and / \\ : * ? \" < > | ; (it is also used as a cvar name by "
     "savepos). Defrag's autorecord demo names work as-is."),
    ("Notes", REPLAY_NOTE),
  ],
  examples=[
    ("mdd_replay_record jump1", "Start recording from where you stand."),
    ("mdd_replay_stoprecord", "Stop and write defrag/replays/jump1.mdd."),
    ("bind F5 \"mdd_replay_record run\"; bind F6 mdd_replay_stoprecord; bind F7 \"mdd_replay_start run\"",
     "Record, stop and play back on three keys."),
  ],
  related=["mdd_replay_stoprecord", "mdd_replay_start", "mdd_replay_telerecord"])

E(name="mdd_replay_telerecord", kind="command", group="replay",
  usage=["mdd_replay_telerecord <name>"],
  summary="Records a replay starting with the first usercmd after the next teleporter.",
  sections=[
    ("Information",
     "Starts recording replay <name> with the first usercmd after you exit the NEXT teleporter. The teleporter's "
     "destination is stored in the replay so mdd_replay_telestart only triggers on that same exit. The commands that "
     "were already in flight when the teleport showed up are pulled from the client's command buffer, so nothing is "
     "lost. No cheats involved. Stop with mdd_replay_stoprecord."),
    ("Notes", REPLAY_NOTE),
  ],
  examples=[
    ("mdd_replay_telerecord room2", "Arm it, then walk into the teleporter: recording starts on the other side."),
    ("mdd_replay_stoprecord", "Stop and save."),
    ("mdd_replay_telestart room2", "Later: arm playback and go through the same teleporter."),
  ],
  related=["mdd_replay_telestart", "mdd_replay_stoprecord", "mdd_replay_record"])

E(name="mdd_replay_stoprecord", kind="command", group="replay",
  usage=["mdd_replay_stoprecord"],
  summary="Stops recording and writes the replay file.",
  sections=[("Information",
             "Stops the current recording and writes defrag/replays/<name>.mdd. Recording also stops by itself after "
             "10 minutes (buffer full).")],
  examples=[("mdd_replay_stoprecord", "Finish the replay started with mdd_replay_record or mdd_replay_telerecord."),
            ("bind F6 mdd_replay_stoprecord", "On a key.")],
  related=["mdd_replay_record", "mdd_replay_telerecord"])

E(name="mdd_replay_start", kind="command", group="replay",
  usage=["mdd_replay_start <name> [<name> ...]"],
  summary="Puts you at a replay's start position and plays its input.",
  sections=[
    ("Information",
     "Loads replay <name>, puts you at its stored start position (placeplayer, a server command that needs cheats) "
     "and starts feeding the recorded input as soon as the teleport shows up in a snapshot. Stops by itself at the end "
     "or with mdd_replay_stop. If cheats are off, placeplayer can't run, so the input is simply played from wherever "
     "you are standing, immediately. A replay recorded with telerecord started this way also just plays from here."),
    ("Chaining",
     "Several names can be given (up to 16): they play back to back, the next one's first usercmd following the "
     "previous one's last. Only the FIRST replay of a chain gets the start synchronisation; the rest just continue "
     "the input stream."),
    ("Notes", REPLAY_NOTE),
  ],
  examples=[
    ("mdd_replay_start jump1", "Go back to where jump1 was recorded and replay it (needs cheats for the position)."),
    ("mdd_replay_start part1 part2 part3", "Play three replays back to back."),
    ("devmap mymap; mdd_replay_start jump1", "Load the map with cheats so the start position can be restored."),
  ],
  related=["mdd_replay_record", "mdd_replay_stop", "mdd_replay_telestart", "mdd_replay_debug"])

E(name="mdd_replay_telestart", kind="command", group="replay",
  usage=["mdd_replay_telestart <name> [<name> ...]"],
  summary="Plays a replay starting when you exit the teleporter it was recorded from.",
  sections=[
    ("Information",
     "Loads replay <name> and plays it back starting with the first usercmd after you exit the SAME teleporter it was "
     "recorded from. Teleports landing elsewhere (other teleporters, respawns) are ignored and it stays armed. No "
     "cheats needed. Meant for replays made with mdd_replay_telerecord; a replay made with mdd_replay_record has no "
     "exit position stored and triggers on the next teleport of any kind. Stop with mdd_replay_stop."),
    ("Chaining",
     "Several names can be given (up to 16): they play back to back; only the first waits for the teleporter."),
    ("Notes", REPLAY_NOTE),
  ],
  examples=[
    ("mdd_replay_telestart room2", "Arm it and walk into the teleporter; the recorded input takes over on the other side."),
    ("mdd_replay_telestart room2 room3", "Chain a second replay straight after the first."),
    ("mdd_replay_stop", "Disarm it again."),
  ],
  related=["mdd_replay_telerecord", "mdd_replay_stop", "mdd_replay_start"])

E(name="mdd_replay_stop", kind="command", group="replay",
  usage=["mdd_replay_stop"],
  summary="Stops or disarms playback.",
  sections=[("Information",
             "Stops a running (or armed) playback, releases all keys and restores your cvars. Playback also stops by "
             "itself when the replay ends.")],
  examples=[("mdd_replay_stop", "Take control back."), ("bind F8 mdd_replay_stop", "Panic key.")],
  related=["mdd_replay_start", "mdd_replay_telestart"])

E(name="mdd_replay_debug", kind="cvar", group="replay", default="0",
  usage=["mdd_replay_debug <0|1>"],
  summary="Console output about replay sync points.",
  sections=[("Information",
             "Console output about replay sync points: when the teleport was seen, which serverTime recorded cmd 0 maps "
             "to, how many ms were skipped, grid vs time-based matching.")],
  examples=[("mdd_replay_debug 1", "Check why a playback started late or drifted.")],
  related=["mdd_replay_start", "mdd_replay_telestart"])

# --------------------------------------------------------------------------------------------- input
E(name="mdd_input_stagger_min", kind="cvar", group="input", default="8",
  usage=["mdd_input_stagger_min <ms>", "mdd_input_stagger_max <ms>"],
  summary="Lower end of the randomizer behind every automated jump and shot.",
  sections=[
    ("Information",
     "mdd_input_stagger_min..mdd_input_stagger_max is the one randomizer behind every automated jump and shot "
     "(+mdd_jumpshoot, +mdd_rocketsync, +mdd_rocketstack, mdd_grenade_jump / shoot / sync, +mdd_overbounce_jump, pad "
     "shots). Defaults 8 and 64.\n\n"
     "Values are whole usercmds: the range is rounded up to usercmd counts (8..64 = 1..8 usercmds at 125 fps) and "
     "every count is equally likely. Every automated key press is held for a random value from this range. When jump "
     "and attack are pressed as a pair (within 150 ms of each other), the second one is released a random value from "
     "this range AFTER the first one's release, and the press gap of +mdd_jumpshoot is drawn from it too. Two "
     "automated key events are never put in the same usercmd.\n\n"
     "The (press gap, first hold, release gap) pattern of every pair is compared with the last 256 patterns and "
     "re-rolled, so no two jump + shots in a demo look alike."),
    ("Notes", "Replaces the old mdd_input_time / mdd_input_time_randomize. mdd_input_debug 1 prints the real usercmd "
              "times of every pair."),
  ],
  examples=[("mdd_input_stagger_min 8; mdd_input_stagger_max 64", "Defaults."),
            ("mdd_input_stagger_min 8; mdd_input_stagger_max 16", "Tight: everything within one or two usercmds."),
            ("mdd_input_debug 1", "Print what was really sent.")],
  related=["mdd_input_stagger_max", "mdd_input_debug", "mdd_jumpshoot"])

E(name="mdd_input_stagger_max", kind="cvar", group="input", default="64",
  usage=["mdd_input_stagger_min <ms>", "mdd_input_stagger_max <ms>"],
  summary="Upper end of the randomizer behind every automated jump and shot.",
  sections=[("Information",
             "Upper end of the range every automated key hold, release stagger and jump-shot press gap is drawn from. "
             "See mdd_input_stagger_min for the full description. Default 64 (8 usercmds at 125 fps).")],
  examples=[("mdd_input_stagger_max 64", "Default."),
            ("mdd_input_stagger_max 32", "Faster key releases: at most four usercmds.")],
  related=["mdd_input_stagger_min", "mdd_input_debug"])

E(name="mdd_input_debug", kind="cvar", group="input", default="0",
  usage=["mdd_input_debug <0|1|2>"],
  summary="Prints the real usercmd times of automated key presses.",
  sections=[("Information",
             "1: after every automated jump + attack pair has been released, prints the usercmd times of the four "
             "events, how long each key was held, the press gap and the release gap (and the gap that was rolled), "
             "whatever feature sent them.\n\n"
             "2: also prints every single automated tap (pad shots, autojump, lone jumps) with its press and release "
             "times.")],
  examples=[("mdd_input_debug 1", "Verify the stagger of jump + shot pairs before recording a demo."),
            ("mdd_input_debug 2", "Include single taps.")],
  related=["mdd_input_stagger_min", "mdd_jumpshoot_debug"])

# --------------------------------------------------------------------------------------------- hud
E(name="mdd_yaw", kind="cvar", group="hud", default="",
  usage=["mdd_yaw <angle> [<angle> ...]"],
  summary="Marks yaw angles on screen with vertical lines, like mdd_pitch does for pitch.",
  sections=[("Information",
             "Marks one or more absolute yaw angles with a vertical line where that heading projects on screen, the "
             "yaw counterpart of mdd_pitch. Empty = off. Position and size come from mdd_yaw_ywh, the colour from "
             "mdd_yaw_rgba.")],
  examples=[("mdd_yaw 90 270", "Mark north and south."),
            ("mdd_yaw 0 90 180 270", "Mark all four axis directions, e.g. to find the quadrant for a rocket or plasma overbounce."),
            ("mdd_yaw \"\"", "Off.")],
  related=["mdd_yaw_ywh", "mdd_yaw_rgba"])

E(name="mdd_yaw_ywh", kind="cvar", group="hud", default="236 1 8",
  usage=["mdd_yaw_ywh <y> <width> <height>"],
  summary="Position and size of the mdd_yaw lines.",
  sections=[("Information",
             "Where the mdd_yaw lines are drawn: y of the top edge, line width and line height, in the 640x480 virtual "
             "screen. Default 236 1 8 (a short tick at the crosshair).")],
  examples=[("mdd_yaw_ywh 236 1 8", "Default tick at crosshair height."),
            ("mdd_yaw_ywh 0 1 480", "Full-height lines."),
            ("mdd_yaw_ywh 200 2 80", "Thicker, taller marks.")],
  related=["mdd_yaw", "mdd_yaw_rgba"])

E(name="mdd_yaw_rgba", kind="cvar", group="hud", default=".8 .8 .8 .8",
  usage=["mdd_yaw_rgba <r> <g> <b> <a>"],
  summary="Colour of the mdd_yaw lines.",
  sections=[("Information", "Colour and opacity of the mdd_yaw lines, each 0..1. Default .8 .8 .8 .8.")],
  examples=[("mdd_yaw_rgba 1 0 0 1", "Solid red."), ("mdd_yaw_rgba .8 .8 .8 .4", "Faint grey.")],
  related=["mdd_yaw", "mdd_yaw_ywh"])

# --------------------------------------------------------------------------------------------- console
E(name="mdd_search", kind="command", group="console",
  usage=["search <pattern> [<pattern> ...]", "mdd_search <pattern> [<pattern> ...]"],
  summary="Finds cvars and commands by name, by engine description and by help text.",
  sections=[
    ("Information",
     "Searches four things, in this order:\n\n"
     "1. The names of ALL cvars the client knows: the engine's (cg_, r_, cl_, m_, ...), defrag's (df_, ...) and "
     "the proxymod's (mdd_). Printed with their current values.\n\n"
     "2. The names of ALL commands, including +buttons.\n\n"
     "3. The descriptions of engine cvars: the line the engine prints under the value when you type a cvar "
     "without one (\\m_side). Each hit shows the cvar, its current value and the description. A cvar is listed "
     "here when its name or its description matches.\n\n"
     "4. The help files in defrag/system/help: defrag's own and the proxymod's. Each hit shows the file name and "
     "the first matching line; \"? <name>\" shows the whole file.\n\n"
     "\"search\" and \"mdd_search\" are the same command."),
    ("Patterns",
     "* is any run of characters (including none), ? is exactly one character, [a-z] is one character out of a "
     "set. Case does not matter. A pattern without any wildcard is searched as \"contains\": search mouse is "
     "search *mouse*. Several patterns can be given at once (up to 8); put a phrase in quotes: "
     "search \"mouse moves\".\n\n"
     "In names a pattern starts at the beginning of the name and is open at the end (cg_*time also lists "
     "cg_drawTimer; nothing is missed, you can only get extra). In descriptions and help text it matches anywhere "
     "in a line."),
    ("Notes",
     "The engine gives a cgame no way to list cvars or commands, read a description or list a folder, so:\n\n"
     "Names (1, 2) come from the engine's own cvarlist and cmdlist run with your pattern. The letters in front of "
     "each cvar are cvarlist's flags (S serverinfo, U userinfo, R rom, I init, A archive, L latch, C cheat). A "
     "command the server interprets shows up only if the client registered its name for tab completion.\n\n"
     "Descriptions (3) are a copy of oDFe's, built into the DLL. Engine cvars that oDFe gives no description "
     "(m_accel, for example) have none here either, and on another engine the texts are still oDFe's. Cvars of "
     "defrag itself have no descriptions; their documentation is the help files.\n\n"
     "Help files (4) are opened by name from a list built into the DLL: every proxymod help file and the ones "
     "DeFRaG 1.91.31 ships. A help file you add yourself under another name is not searched."),
  ],
  examples=[
    ("search mouse", "Everything about the mouse: m_ and cl_mouse cvars by name, plus every description and help line that mentions it."),
    ("search cg_*time", "Every cg_ cvar or command with \"time\" after the prefix: cg_centertime, ..."),
    ("search cg_crosshair*", "Everything that starts with cg_crosshair."),
    ("search *_*time*", "Anything with an underscore followed somewhere by \"time\"."),
    ("search \"mouse moves\"", "A phrase: only the descriptions of m_pitch, m_forward and m_side contain it."),
    ("search +mdd*", "All proxymod hold buttons."),
    ("search overbounce", "Which of your tools and which defrag settings deal with overbounces."),
    ("search r_*gamma* cg_draw?d*", "Two patterns in one go."),
  ],
  related=["alias"])

ALIAS_NOTE = (
  "Aliases are saved automatically to mdd_aliases.txt in the defrag folder and loaded again on every map load, so "
  "you create one once. Don't put alias lines in autoexec.cfg: it runs before the cgame exists, when the command "
  "is not there yet. Key binds to an alias (bind x +zoomfov) are saved by the engine like any other bind.\n\n"
  "The engine runs its own commands first, then cvars, then defrag's commands, then aliases - the Quake 1 order. "
  "An alias therefore cannot replace any of those. Engine command names, cvar names and mdd_ names are refused "
  "with a message; a defrag command name can't be detected and such an alias would simply never run.\n\n"
  "\"mdd_alias\" and \"mdd_unalias\" are the same commands under names no engine will ever take."
)

E(name="alias", kind="command", group="console",
  usage=["alias <name> <commands>", "alias +<name> <+button>", "alias +<name> <cvar> <on> [<off>]",
         "alias            (list all)", "alias <name>     (show one)"],
  summary="User-defined commands as in Quake 1 and 2, plus + aliases for buttons and cvars.",
  sections=[
    ("Information",
     "alias <name> <commands> creates the command <name>, which runs <commands>. Bound to a key it behaves exactly "
     "as if the key were bound to the commands. Several commands need quotes: alias rec \"echo go; record\". "
     "Defining a name again replaces it. Names are not case sensitive, at most 31 characters; the commands at most "
     "511."),
    ("+ aliases",
     "A name starting with + makes a hold command: a key bound to +name runs it on press and its release on "
     "letting go, like +attack.\n\n"
     "To a button: alias +grapple +button5. The press runs +button5 and the release runs -button5 automatically, "
     "with the engine's key number passed through, so it behaves exactly like a key bound to +button5. With "
     "several commands (alias +x \"+attack; echo hi; +button5\") every part starting with + is released again; "
     "the other parts run on the press only. If you define an alias -name yourself, it runs on release instead of "
     "the automatic one.\n\n"
     "To a cvar: alias +zoomfov cg_fov 60 120 sets cg_fov to 60 on press and to 120 on release. With one value "
     "(alias +zoomfov cg_fov 60) the release puts back whatever cg_fov was at the moment of the press. Key repeat "
     "does nothing, and with two keys bound to it the release happens when the last one lets go. Typing -zoomfov "
     "in the console sets the second value at any time.\n\n"
     "The cvar form is: a + name, then one word that does not start with + or -, then one or two values. To make "
     "a + alias run a command that happens to look like that, quote it: alias +hi \"say hello there\"."),
    ("Notes", ALIAS_NOTE + "\n\n"
     "An alias that runs itself (alias a a) is stopped with a message instead of hanging the game. Redefining or "
     "removing a + alias lets go of whatever it was holding. A held cvar alias is released when the map changes."),
  ],
  examples=[
    ("alias ss screenshotjpeg", "\"ss\" takes a screenshot; bind F12 ss works too."),
    ("alias +grapple +button5", "bind mouse2 +grapple holds button5 while mouse2 is down."),
    ("alias +zoomfov cg_fov 60 120", "bind mouse3 +zoomfov: 60 while held, 120 when released."),
    ("alias +zoomfov cg_fov 60", "Same, but the release restores the fov you had before."),
    ("alias +zoom \"cg_fov 60; sensitivity 2\"", "Press side of a two-cvar zoom..."),
    ("alias -zoom \"cg_fov 120; sensitivity 4\"", "...and its release, defined by hand."),
    ("alias +hop \"+mdd_autojump; +mdd_overbounce_jump\"", "One short name for two proxymod buttons."),
    ("alias", "List every alias, in a form you can paste back."),
  ],
  related=["unalias", "mdd_search"])

E(name="unalias", kind="command", group="console",
  usage=["unalias <name> [<name> ...]"],
  summary="Removes aliases.",
  sections=[
    ("Information",
     "Removes the named aliases and saves the list. A + alias that is being held is let go first (buttons "
     "released, cvar put back). Removing +name does not remove an alias -name you defined yourself; name both."),
    ("Notes",
     "The removed name stays in tab completion until the next map load: asking the engine to remove a command by "
     "name is not safe on every engine, so the proxymod never does it. Keys still bound to the name do nothing."),
  ],
  examples=[("unalias ss", "Remove one."),
            ("unalias +zoom -zoom", "Remove a press alias and its hand-made release."),
            ("alias", "Check what is left.")],
  related=["alias"])

CAPTURE_NOTE = (
  "The engine gives a cgame no access to the console, so the text is read from the engine's own \"condump\" "
  "(written to mdd_console.txt in the defrag folder and removed again; it is run through defrag's \"silent\", so "
  "the engine does not announce it). The dump is the console as stored: rows "
  "of the console's width, without colours, and with oDFe's time stamps if con_timestamp is on. The time stamps "
  "are cut off and rows that the console wrapped are put back together into whole lines.\n\n"
  "Putting rows back together needs the console's width, which is measured with a marker line: "
  "\"---capture#N-----\" drawn across the whole console, with one dash left over on the next row. A command's "
  "output is what follows its marker. For the whole console the marker is only needed once (and again after a "
  "resolution or con_scale change).\n\n"
  "One case can't be told apart afterwards: a line that ends within a word's length of the right edge, followed "
  "by a line starting with a word too long to have fit behind it, looks exactly like one wrapped line, and the "
  "two are joined. Lines well short of the edge are never touched.\n\n"
  "The console only holds a limited scrollback: if a command prints more than that, its beginning is gone and "
  "nothing is returned."
)

E(name="clipboard", kind="command", group="console",
  usage=["clipboard", "clipboard <number>", "clipboard <cvar>", "clipboard <file>.cfg", "clipboard <command> [...]"],
  summary="Copies the console, a cvar's value or a command's output to the Windows clipboard.",
  sections=[
    ("Information",
     "clipboard alone copies everything that is in the console (the whole scrollback, not only what is on "
     "screen). clipboard <number> copies the last <number> lines; a line the console had to wrap counts as "
     "one.\n\n"
     "clipboard <cvar> copies the value of the cvar, exactly as stored (colour codes included).\n\n"
     "clipboard <command> runs the command and copies what it printed; everything after the first word is passed "
     "on to the command. clipboard <file>.cfg runs \"exec <file>.cfg\" and copies its output.\n\n"
     "Wrapped lines are copied as whole lines, with line breaks only where the output really had them. A line "
     "confirms what was copied, with the number of lines and characters. The typed clipboard line and that "
     "confirmation are not part of the copy."),
    ("Notes", CAPTURE_NOTE + "\n\n"
     "At most about 2 million characters are copied; if the console holds more, whole lines are dropped from "
     "the top and a second line says how many. A cvar whose value is empty can't be told from a word that is no "
     "cvar, so it is run as a command and you get the engine's \"name is ...\" line. Windows only."),
  ],
  examples=[
    ("clipboard", "The whole console, e.g. to paste a debug log somewhere."),
    ("clipboard 10", "The last 10 lines."),
    ("clipboard name", "Your player name, colour codes and all."),
    ("clipboard mapinfo", "The mapinfo report of the current map."),
    ("clipboard search mouse", "A command with arguments."),
    ("clipboard autoexec.cfg", "Whatever executing the config prints (errors, unknown commands)."),
    ("bind F10 clipboard", "On a key."),
  ],
  related=["grep", "mapinfo", "mdd_search"])

E(name="history", kind="command", group="console",
  usage=["history [<count>]", "history #<n>", "history #<a>:<b>", "history <text> [<count>]", "history !<n>"],
  summary="Shows the lines you typed into the console, far beyond the engine's own 32, across sessions.",
  sections=[
    ("Information",
     "history shows the last 25 lines entered in the console, oldest first, each with its entry number and the "
     "time it was entered. A count gives that many, 100 at most; 0 means the default 25.\n\n"
     "#<n> shows entry <n>. #<a>:<b> shows a range; either end may be left out (#500: is everything from 500 on, "
     "#:500 everything up to it) and a negative number counts from the end (#-1 is the newest entry, #-10: the last "
     "ten). A range prints 100 lines at a time and says how many are left.\n\n"
     "Anything that is not a number is searched for: history snap shows the last 25 entries containing snap, "
     "history snap 60 the last 60. Case does not matter, * and ? are wildcards. To search for a number put a "
     "wildcard on it: history *125*.\n\n"
     "!<n> runs entry <n> again. Only commands are run: a chat line is not sent again, and neither is an entry that "
     "itself runs an entry."),
    ("Where it comes from",
     "The engine remembers only the last 32 lines and a cgame can't ask it for them, but it writes them to the file "
     "q3history in the mod folder each time a line is entered. That file is read twice a second and what is new in "
     "it is added to a list of 2000 entries kept in mdd_history.txt, which is read back when the game starts. Entry "
     "numbers are never reused, so a number you noted still means the same line later.\n\n"
     "Lines entered while no map is loaded are picked up when one is, as long as no more than 32 were entered in "
     "between; they have no time. A line entered twice in a row is one entry, as it is for the engine."),
    ("Notes",
     "Lines that contain the word password are not recorded.\n\n"
     "The output is ordinary console text: clipboard history 50 copies it, grep \"history 100\" r'bind' filters it."),
  ],
  examples=[
    ("history", "The last 25 lines."),
    ("history 60", "The last 60."),
    ("history #412", "Entry 412."),
    ("history #400:420", "Entries 400 to 420."),
    ("history #-5:", "The last five, by range."),
    ("history mdd_snap", "The last 25 entries that mention mdd_snap."),
    ("history \"bind *shift*\" 10", "The last 10 binds of a shift key."),
    ("history !412", "Run entry 412 again."),
    ("clipboard history 40", "Copy the last 40 lines to the clipboard."),
  ],
  related=["clipboard", "grep", "mdd_search", "alias"])

E(name="grep", kind="command", group="console",
  usage=["grep \"<command>\" r'<regex>'", "grep \"<command>\" r'<regex>' <file>"],
  summary="Runs a command and prints what a regular expression finds in its output.",
  sections=[
    ("Information",
     "Runs <command>, searches every line it printed with <regex>, and prints each match on a line of its own, "
     "followed by a count. What is printed is the matched text, not the line it was found in: to get whole "
     "lines, let the regex cover the line (r'.*word.*'). Lines are searched one at a time, so ^ and $ are the "
     "start and end of a line.\n\n"
     "The command goes in double quotes; it can be several commands separated by ; . The regex goes in r'...'; "
     "a ' inside it is written \\'. Both are required.\n\n"
     "With a file name after the regex the matches are written to that file in the defrag folder instead of "
     "printed, one per line. The name may contain letters, digits, _ - . and / and must end in .txt or .log "
     "(.txt is added if there is no ending)."),
    ("Regex",
     "Perl / Python style: literals, . , [abc] [a-z] [^...], \\d \\D \\w \\W \\s \\S, \\b \\B, ^ $, ( ) and "
     "(?: ) for grouping, | for alternatives, * + ? {n} {n,} {n,m}, each lazy with a trailing ? (*? +?), "
     "\\t \\xHH, and (?i) at the very start to ignore case. Checked against Python's re on a few thousand "
     "pattern / text pairs.\n\n"
     "Not supported: backreferences (\\1), lookahead and lookbehind, named groups. Groups only group - the "
     "whole match is printed, not group 1. A regex that would backtrack endlessly on a line gives up on that "
     "line and says so."),
    ("What the console does to the line",
     "The engine splits the line into words before the proxymod sees it, and three things cannot be undone "
     "afterwards. An unquoted ; ends the command. // and /* start a comment and the rest of the line is "
     "dropped. A double quote starts or ends a word. A regex that needs one of these is written inside double "
     "quotes as a whole - \"r'a;b'\" - or with \\x3b for ; , \\x2f for / and \\x22 for a double quote.\n\n"
     "Spaces in the regex are fine, but several spaces in a row arrive as one; write \\s+ or \\x20 for exact "
     "spacing."),
    ("Notes", CAPTURE_NOTE + "\n\nThe command's own output still scrolls through the console before the matches: "
     "it has to be printed to be read. At most 2000 matches are printed; a file gets all of them."),
  ],
  examples=[
    ("grep \"cvarlist cg_*\" r'cg_\\w*time\\w*'", "Names of all cg_ cvars with \"time\" in them."),
    ("grep \"mapinfo\" r'.*weapon.*'", "Whole lines of the map report that mention weapon."),
    ("grep \"cmdlist\" r'^\\+mdd_\\w+'", "Every proxymod hold button."),
    ("grep \"cvarlist\" r'(?i)\\w*mouse\\w*'", "Ignore case."),
    ("grep \"mapinfo\" r'\\d+:\\d+\\.\\d+'", "Just the times from the map report."),
    ("grep \"pk3files *.bsp\" r'maps\\x2f\\w+' maps.txt", "All map paths into defrag/maps.txt; \\x2f is the / the console would eat."),
    ("grep \"exec autoexec.cfg\" r'.*[Uu]nknown.*'", "Lines a config complains about."),
  ],
  related=["match", "clipboard", "mdd_search", "pk3search"])

E(name="mapinfo", kind="command", group="console",
  usage=["mapinfo", "mapinfo <map>"],
  summary="What is in a map: pk3, size, weapons, items, functions, surfaces, every entity class, your best times.",
  sections=[
    ("Information",
     "Without a name it describes the map you are on; with one, any map the game can load (mapinfo runtfm; "
     "maps/x.bsp and x.bsp are accepted too). It reads the .bsp file itself and prints:\n\n"
     "Header: the map's title (the worldspawn message, which usually names the author), the bsp path and size, "
     "and every pk3 that contains the map - the first one listed is the one that wins, the others are older or "
     "duplicate copies. At the very end the engine's own answer to \"which maps/<map>.bsp\" is printed too.\n\n"
     "Size: number of entities, triggers, brush entities, brushes, drawn surfaces and shaders.\n\n"
     "Type: whether it is a timed run (start / stop timers, checkpoints), whether frags or score are used "
     "(target_fragsFilter, target_score), number of spawn points.\n\n"
     "Weapons: each weapon with its count, and how many of them are handed out by a target_give instead of "
     "lying in the map. Then ammo, items and powerups.\n\n"
     "Functions: jump pads, push targets, target_speed, teleporters, doors and buttons (with how many are "
     "shootable), platforms, trains, hurt triggers, item givers, shooters, timers and so on.\n\n"
     "Surfaces: slick, no-fall-damage and ladder surfaces (counted in brush sides), lava, slime, water and fog "
     "(counted in brushes).\n\n"
     "All entities by class, most frequent first.\n\n"
     "Your best times: defrag's own record files for this map (system/records), per mode and physics."),
    ("Notes",
     "\"Map length\" is shown as your own best times, the only length the game has on disk. They are read from "
     "defrag's .rec files, whose layout was worked out from files with known times, not from documentation; if a "
     "time looks wrong, tell me which map.\n\n"
     "The pk3 list comes from reading the mod folder and the base game folder directly (see "
     "pk3search). The first mapinfo after starting the PC can take a few seconds while Windows reads them; after "
     "that it is immediate.\n\n"
     "Counts are what the map file contains. Whether a weapon can actually be reached, or a trigger is ever "
     "fired, is not something a file can tell."),
  ],
  examples=[
    ("mapinfo", "The map you are playing."),
    ("mapinfo runtfm", "Any other map by name, without loading it."),
    ("bind F9 mapinfo", "On a key."),
    ("mapinfo; condump mapinfo.txt", "Save the report to a text file."),
  ],
  related=["pk3search", "mdd_search"])

PK3_NOTE = (
  "The engine gives a cgame no way to list files, so this reads the disk itself: the mod folder is the folder "
  "the proxymod DLL was loaded from, the base game folder (baseq3) is next to it, and a pk3 is a zip file whose "
  "list of names sits at its end and is read without unpacking anything. Only pk3 archives are searched, not "
  "the loose files of those folders, and not other mod folders.\n\n"
  "Nothing is cached: every search reads the archives again, so it always shows what is on disk. With over a "
  "thousand pk3s the first search after starting the PC takes a few seconds, later ones well under a second. "
  "At most 1000 lines are printed per list; the count at the end is always the full number."
)

E(name="pk3search", kind="command", group="console",
  usage=["pk3search <pattern> [<pattern> ...]"],
  summary="Finds files and folders by name in every pk3, and says which pk3 each is in.",
  sections=[
    ("Information",
     "Searches the names of all files and all folders in every pk3 of the mod folder and the base game folder. "
     "Two lists are printed: files first, then folders. Each line is the pk3 followed by the path inside it. "
     "pk3files prints only the file list, pk3folders only the folder list."),
    ("Patterns",
     "* is any run of characters, ? exactly one character, [a-z] one character out of a set; case does not "
     "matter.\n\n"
     "Without a wildcard it is a \"contains\" search: pk3search rocket finds every name with rocket in it.\n\n"
     "With a wildcard the whole name has to match, the name being the last part of the path, with or without "
     "its extension: rocket* is names that start with rocket, *rocket names that end with it (rocket.tga "
     "counts), *.arena every arena script, *rock*fire* anything with both in that order.\n\n"
     "To match the whole path instead of the name, put a backslash in the pattern: pk3files maps\\*run*. "
     "A forward slash works only inside quotes (pk3files \"maps/*run*\"): the console treats /* as the start "
     "of a comment and throws away the rest of the line before the command ever sees it.\n\n"
     "Several patterns can be given; a name is listed if any of them matches."),
    ("Notes", PK3_NOTE),
  ],
  examples=[
    ("pk3search rocket", "Every file and folder with \"rocket\" in its name, and the pk3 it is in."),
    ("pk3files *.arena", "All arena scripts."),
    ("pk3files *plasma*.bsp", "Maps with plasma in the name, with their pk3."),
    ("pk3files rocket*", "Files whose name starts with rocket."),
    ("pk3folders sky*", "Folders whose name starts with sky."),
    ("pk3files maps\\*run*", "A whole-path pattern: everything under maps/ with run in it."),
    ("pk3search textures\\*\\lava*", "Whole path again: lava files and folders one level below textures/."),
  ],
  related=["pk3files", "pk3folders", "mapinfo", "mdd_search"])

for _n, _what in (("pk3files", "files"), ("pk3folders", "folders")):
  E(name=_n, kind="command", group="console",
    usage=["%s <pattern> [<pattern> ...]" % _n],
    summary="pk3search for %s only." % _what,
    sections=[
      ("Information",
       "The same search as pk3search, printing only the %s. See pk3search for patterns and details." % _what),
      ("Notes", PK3_NOTE),
    ],
    examples=[("pk3files *.shader", "Every shader script and its pk3.") if _n == "pk3files" else
              ("pk3folders weapons2", "Every pk3 that has a weapons2 folder."),
              ("%s %s" % (_n, "maps\\*run*" if _n == "pk3files" else "textures\\*sky*"), "A whole-path pattern (backslash).")],
    related=["pk3search"])

# --------------------------------------------------------------------------------------------- trajectory
E(name="mdd_player_trajectory_strafe_modes", kind="cvar", group="trajectory", default="0b010",
  usage=["mdd_player_trajectory_strafe_modes <0bXXX>"],
  summary="Which predicted trajectories to draw (also the on/off switch).",
  sections=[("Information",
             "Bitmask of the simulated models to draw; 0 = off.\n\n"
             "1 (0b001) passive: no input except jumps, gravity and collision only.\n\n"
             "2 (0b010) accel: assumes you keep aiming at the same relative position inside the accel zone as now, "
             "i.e. where your jumps will land with your current input.\n\n"
             "4 (0b100) strafebot: ideal strafing with your current keys; the theoretical best."),
            ("Notes", TRAJ_NOTE)],
  examples=[("mdd_player_trajectory_strafe_modes 0b010", "Default: your current-input prediction."),
            ("mdd_player_trajectory_strafe_modes 0b110", "Yours and the strafebot's, to compare."),
            ("mdd_player_trajectory_strafe_modes 0", "Off.")],
  related=["mdd_player_trajectory_display_type", "mdd_player_trajectory_frames"])

E(name="mdd_player_trajectory_display_type", kind="cvar", group="trajectory", default="0b11110",
  usage=["mdd_player_trajectory_display_type <0bXXXXX>"],
  summary="How the predicted trajectory is drawn.",
  sections=[("Information",
             "Bitmask.\n\n1 full bounding boxes.\n\n2 bottom squares only (a flat footprint).\n\n"
             "4 jump and teleport-enter frames always as full boxes.\n\n"
             "8 a connecting line through every simulated frame.\n\n"
             "16 static, world-pinned samples instead of flowing ones (only while you are airborne)."),
            ("Notes", TRAJ_NOTE)],
  examples=[("mdd_player_trajectory_display_type 0b11110", "Default: footprints, jump boxes, line, static."),
            ("mdd_player_trajectory_display_type 0b01000", "Line only."),
            ("mdd_player_trajectory_display_type 0b00101", "Full boxes.")],
  related=["mdd_player_trajectory_strafe_modes", "mdd_player_trajectory_step"])

E(name="mdd_player_trajectory_frames", kind="cvar", group="trajectory", default="270",
  usage=["mdd_player_trajectory_frames <count>"],
  summary="How many frames ahead to predict.",
  sections=[("Information", "Number of simulated frames (8 ms each). Default 270, capped at 2000. Cost grows with it."),
            ("Notes", TRAJ_NOTE)],
  examples=[("mdd_player_trajectory_frames 270", "Default, a little over two seconds."),
            ("mdd_player_trajectory_frames 125", "One second: cheaper.")],
  related=["mdd_player_trajectory_step", "mdd_player_trajectory_trace_entities"])

E(name="mdd_player_trajectory_step", kind="cvar", group="trajectory", default="10",
  usage=["mdd_player_trajectory_step <count>"],
  summary="Draw a sample every N simulated frames.",
  sections=[("Information",
             "Draw a sample every N simulated frames. Jump and teleport-enter frames are always drawn. The connecting "
             "line ignores this."),
            ("Notes", TRAJ_NOTE)],
  examples=[("mdd_player_trajectory_step 10", "Default."), ("mdd_player_trajectory_step 5", "Denser samples.")],
  related=["mdd_player_trajectory_frames", "mdd_player_trajectory_display_type"])

E(name="mdd_player_trajectory_trace_entities", kind="cvar", group="trajectory", default="1",
  usage=["mdd_player_trajectory_trace_entities <0|1>"],
  summary="Also collide the prediction with doors, plats and other brush entities.",
  sections=[("Information",
             "1: also trace against the solid brush entities in your snapshot (doors, plats, trains, buttons), not just "
             "the world. Costs frame rate on entity-heavy maps; set 0 there. Moving entities are traced where they "
             "were last seen."),
            ("Notes", TRAJ_NOTE)],
  examples=[("mdd_player_trajectory_trace_entities 0", "Frame rate drops on a map full of doors: world only."),
            ("mdd_player_trajectory_trace_entities 1", "Default.")],
  related=["mdd_player_trajectory_trace_triggers", "mdd_player_trajectory_frames"])

E(name="mdd_player_trajectory_trace_triggers", kind="cvar", group="trajectory", default="1",
  usage=["mdd_player_trajectory_trace_triggers <0|1>"],
  summary="Apply jump pads and stop at teleporters in the prediction.",
  sections=[("Information",
             "1: jump pads apply their real push to the prediction, and a teleporter highlights the frame that touches "
             "it and ends the prediction there (the destination isn't known to the client)."),
            ("Notes", TRAJ_NOTE)],
  examples=[("mdd_player_trajectory_trace_triggers 1", "Default."),
            ("mdd_player_trajectory_trace_triggers 0", "Ignore pads and teleporters.")],
  related=["mdd_player_trajectory_trace_entities", "mdd_player_trajectory_rgba_trigger"])

for _n, _d, _what in (("passive", ".5 .5 .5 1", "the passive model's samples"),
                      ("strafebot", "0 .5 0 1", "the strafebot model's samples"),
                      ("accel", ".4 .4 0 1", "the accel model's samples"),
                      ("jump", ".8 0 0 1", "jump frames of any model"),
                      ("trigger", "0 .5 1 1", "the frame that touches a teleporter")):
  E(name="mdd_player_trajectory_rgba_" + _n, kind="cvar", group="trajectory", default=_d,
    usage=["mdd_player_trajectory_rgba_%s <r> <g> <b> <a>" % _n],
    summary="Colour of " + _what + ".",
    sections=[("Information", "Colour and strength of %s, each 0..1. Default %s.\n\n"
               "The fourth value (alpha) is how strong it is drawn: 1 full, lower fainter, 0 invisible. The stock "
               "shaders are additive and ignore alpha by themselves, so the colour is multiplied by it before "
               "drawing; .5 .5 .5 1 and 1 1 1 .5 look the same." % (_what, _d)), ("Notes", TRAJ_NOTE)],
    examples=[("mdd_player_trajectory_rgba_%s %s" % (_n, _d), "Default."),
              ("mdd_player_trajectory_rgba_%s 1 1 1 .3" % _n, "Faint white."),
              ("mdd_player_trajectory_rgba_%s %s" % (_n, _d[:-1] + ".25"), "The default colour at a quarter strength.")],
    related=["mdd_player_trajectory_strafe_modes", "mdd_player_trajectory_display_type"])

E(name="mdd_player_trajectory_shader_line", kind="cvar", group="trajectory", default="railCore",
  usage=["mdd_player_trajectory_shader_line <shader>"],
  summary="Shader used for the connecting line.",
  sections=[("Information",
             "Shader NAME (not an image path) for the connecting line. Takes effect immediately. A custom look needs a "
             ".shader script in a pk3 that defines the name."),
            ("Notes", TRAJ_NOTE)],
  examples=[("mdd_player_trajectory_shader_line railCore", "Default.")],
  related=["mdd_player_trajectory_shader_box", "mdd_player_trajectory_display_type"])

E(name="mdd_player_trajectory_shader_box", kind="cvar", group="trajectory", default="bbox_nocull",
  usage=["mdd_player_trajectory_shader_box <shader>"],
  summary="Shader used for the boxes and footprints.",
  sections=[("Information",
             "Shader NAME (not an image path) for every drawn box and footprint. Takes effect immediately. A custom "
             "look needs a .shader script in a pk3 that defines the name."),
            ("Notes", TRAJ_NOTE)],
  examples=[("mdd_player_trajectory_shader_box bbox_nocull", "Default.")],
  related=["mdd_player_trajectory_shader_line", "mdd_player_trajectory_display_type"])

E(name="mdd_player_trajectory_debug", kind="cvar", group="trajectory", default="0",
  usage=["mdd_player_trajectory_debug <0..5>"],
  summary="Developer output for the trajectory prediction.",
  sections=[("Information",
             "Verbosity level, not needed for normal use. 1 every simulated frame, 2 the next predicted jump frame, "
             "3 the strafebot steering chain once per jump, 4 the first 10 frames every render frame, 5 the gathered "
             "entities and triggers. Any nonzero level also prints a timing line. Capture with \\logfile 2."),
            ("Notes", TRAJ_NOTE)],
  examples=[("logfile 2; mdd_player_trajectory_debug 2", "Log the timing line to see what the prediction costs on this map."),
            ("mdd_player_trajectory_debug 0", "Off.")],
  related=["mdd_player_trajectory_frames", "mdd_player_trajectory_trace_entities"])

# --------------------------------------------------------------------------------------------- step-up checker
STEPUP_SEE = ["mdd_stepup_checker"]

E(name="mdd_stepup_checker", kind="cvar", group="trajectory", default="0",
  usage=["mdd_stepup_checker <0|1|2>"],
  summary="Marks the ledge ahead that you are going to step up onto, or going to hit the side of.",
  sections=[
    ("Information",
     "Predicts your movement mdd_stepup_frames ahead, as the player trajectory does, and looks for the first time "
     "your hitbox meets the side of a ledge.\n\n"
     "0: off.\n"
     "1: if you are going to step up onto the ledge, keeping your speed, a lime line is drawn along the ledge's "
     "edge. If you are going to hit the wall below it instead, nothing is drawn.\n"
     "2: the same, and when you are going to hit the wall the line is drawn in cherry red, pulsing."),
    ("What counts as a step-up",
     "The game lifts you onto a ledge when your feet are no more than 18 units below its top as you reach its side, "
     "and you are not moving upward any more at the end of that frame. Then the move carries on over the ledge with "
     "the speed it had. Still rising, or more than 18 units below, the wall stops you: that is the red line. "
     "In CPM a step is also taken while rising during the double-jump window; the prediction knows that.\n\n"
     "A wall whose top is more than mdd_stepup_ledge_height above your feet is a wall, not a ledge, and gets no "
     "line in either mode. Clearing the ledge without touching its side is not a step-up either: no line."),
    ("The line",
     "mdd_stepup_length long (128), on the ledge's top edge, centred on where you are now and moving along the "
     "ledge with you. It is shifted only as far as needed to keep the predicted point of contact on it, and cut "
     "off where the ledge ends. Colours: mdd_stepup_rgba_ok and mdd_stepup_rgba_fail. Pulsing: mdd_stepup_pulse_ok "
     "(0, solid) and mdd_stepup_pulse_fail (3 times a second). Shader: mdd_stepup_shader."),
    ("Notes",
     "The prediction assumes the input mdd_stepup_model says (by default your current input) and, like "
     "the player trajectory, that you jump on every landing. It works with mdd_player_trajectory_strafe_modes 0: "
     "the trajectory does not have to be drawn. mdd_stepup_debug 1 prints the verdict whenever it changes."),
  ],
  examples=[("mdd_stepup_checker 1", "Green line on the ledge when the step-up is on."),
            ("mdd_stepup_checker 2", "Green when it is on, pulsing red when you are about to hit the wall."),
            ("mdd_stepup_checker 2; mdd_stepup_pulse_fail 0", "Both lines solid.")],
  related=["mdd_stepup_frames", "mdd_stepup_model", "mdd_stepup_length", "mdd_stepup_ledge_height",
           "mdd_stepup_rgba_ok", "mdd_stepup_rgba_fail", "mdd_stepup_pulse_ok", "mdd_stepup_pulse_fail",
           "mdd_stepup_shader", "mdd_stepup_debug", "mdd_player_trajectory_strafe_modes"])

E(name="mdd_stepup_frames", kind="cvar", group="trajectory", default="270",
  usage=["mdd_stepup_frames <count>"],
  summary="How many frames ahead mdd_stepup_checker looks for a ledge.",
  sections=[("Information",
             "Number of simulated frames (8 ms each) the step-up checker predicts. Default 270, a little over two "
             "seconds, capped at 2000. The prediction stops at the first ledge it finds, so a high value only "
             "costs time when there is nothing ahead. Lower it if the line shows up for ledges you don't care "
             "about yet.")],
  examples=[("mdd_stepup_frames 270", "Default."),
            ("mdd_stepup_frames 60", "Only ledges you reach within half a second.")],
  related=STEPUP_SEE + ["mdd_player_trajectory_frames"])

E(name="mdd_stepup_model", kind="cvar", group="trajectory", default="1",
  usage=["mdd_stepup_model <0|1|2>"],
  summary="Which input mdd_stepup_checker assumes you keep giving.",
  sections=[("Information",
             "0: none. You only coast and fall.\n"
             "1: your current input: you keep aiming at the same relative position inside the accel zone as now "
             "(the player trajectory's accel model). Default.\n"
             "2: the strafebot's ideal strafing.")],
  examples=[("mdd_stepup_model 1", "Default: what happens if you keep doing what you are doing."),
            ("mdd_stepup_model 0", "What happens if you let go of everything.")],
  related=STEPUP_SEE + ["mdd_player_trajectory_strafe_modes"])

E(name="mdd_stepup_length", kind="cvar", group="trajectory", default="128",
  usage=["mdd_stepup_length <units>"],
  summary="Length of the line mdd_stepup_checker draws on the ledge.",
  sections=[("Information",
             "Length of the line in units, half to each side of you along the ledge's edge. It is shorter where the "
             "ledge ends sooner. Values below 16 count as 16.")],
  examples=[("mdd_stepup_length 128", "Default."), ("mdd_stepup_length 256", "A longer line.")],
  related=STEPUP_SEE)

E(name="mdd_stepup_ledge_height", kind="cvar", group="trajectory", default="64",
  usage=["mdd_stepup_ledge_height <units>"],
  summary="How far above your feet a wall's top can be and still count as a ledge.",
  sections=[("Information",
             "When the prediction runs into a wall, the checker looks for a walkable top up to this many units above "
             "your feet at that moment. Found: it is a ledge you failed to step onto, and mdd_stepup_checker 2 "
             "marks it red. Not found: it is a plain wall and nothing is drawn. Only the red line depends on "
             "this; a step-up is always marked. Values below 18 count as 18.")],
  examples=[("mdd_stepup_ledge_height 64", "Default."),
            ("mdd_stepup_ledge_height 24", "Red only when you miss the step by a few units.")],
  related=STEPUP_SEE)

E(name="mdd_stepup_rgba_ok", kind="cvar", group="trajectory", default=".2 1 0 1",
  usage=["mdd_stepup_rgba_ok <r> <g> <b> <a>"],
  summary="Colour of the step-up line.",
  sections=[("Information", "Red, green, blue and alpha from 0 to 1 for the line drawn when you are going to step up. "
                            "Default lime.")],
  examples=[("mdd_stepup_rgba_ok .2 1 0 1", "Default, lime."), ("mdd_stepup_rgba_ok 0 1 1 1", "Cyan.")],
  related=STEPUP_SEE + ["mdd_stepup_rgba_fail", "mdd_stepup_pulse_ok"])

E(name="mdd_stepup_rgba_fail", kind="cvar", group="trajectory", default=".87 .05 .2 1",
  usage=["mdd_stepup_rgba_fail <r> <g> <b> <a>"],
  summary="Colour of the line for a ledge whose wall you are going to hit.",
  sections=[("Information", "Red, green, blue and alpha from 0 to 1 for the line mdd_stepup_checker 2 draws when "
                            "the wall is going to stop you. Default cherry red.")],
  examples=[("mdd_stepup_rgba_fail .87 .05 .2 1", "Default, cherry."), ("mdd_stepup_rgba_fail 1 .5 0 1", "Orange.")],
  related=STEPUP_SEE + ["mdd_stepup_rgba_ok", "mdd_stepup_pulse_fail"])

E(name="mdd_stepup_pulse_ok", kind="cvar", group="trajectory", default="0",
  usage=["mdd_stepup_pulse_ok <times per second>"],
  summary="Pulse rate of the step-up line; 0 is solid.",
  sections=[("Information", "How many times a second the step-up line fades to about a third of its brightness and "
                            "back. 0, the default, draws it solid.")],
  examples=[("mdd_stepup_pulse_ok 0", "Default, solid."), ("mdd_stepup_pulse_ok 2", "A slow pulse.")],
  related=STEPUP_SEE + ["mdd_stepup_pulse_fail"])

E(name="mdd_stepup_pulse_fail", kind="cvar", group="trajectory", default="3",
  usage=["mdd_stepup_pulse_fail <times per second>"],
  summary="Pulse rate of the wall line; 0 is solid.",
  sections=[("Information", "How many times a second the red line fades to about a third of its brightness and "
                            "back. Default 3. 0 draws it solid.")],
  examples=[("mdd_stepup_pulse_fail 3", "Default."), ("mdd_stepup_pulse_fail 6", "Faster."),
            ("mdd_stepup_pulse_fail 0", "Solid.")],
  related=STEPUP_SEE + ["mdd_stepup_pulse_ok"])

E(name="mdd_stepup_shader", kind="cvar", group="trajectory", default="railCore",
  usage=["mdd_stepup_shader <shader>"],
  summary="Shader the step-up checker's line is drawn with.",
  sections=[("Information", "The line is a rail-core beam. railCore, the default, is the shader the player "
                            "trajectory's line uses.")],
  examples=[("mdd_stepup_shader railCore", "Default.")],
  related=STEPUP_SEE + ["mdd_player_trajectory_shader_line"])

E(name="mdd_stepup_debug", kind="cvar", group="trajectory", default="0",
  usage=["mdd_stepup_debug <0|1>"],
  summary="Prints the step-up checker's verdict whenever it changes.",
  sections=[("Information",
             "1 prints a [stepup] line each time the verdict changes: step-up or wall, in how many frames, how far "
             "your feet will be below the ledge's top and the height of that top; or that nothing is ahead. Not "
             "saved to the config.")],
  examples=[("mdd_stepup_debug 1", "See why a ledge is red: more than 18 below, or still rising.")],
  related=STEPUP_SEE)

# --------------------------------------------------------------------------------------------- demos, match
DEMO_NAME_NOTE = (
  "Demos are told apart by their file names alone, as defrag's autorecord writes them: "
  "<map>[<gametype>.<physics>]<mm.ss.mmm>(<player>.<country>).dm_68, with an optional .<mode> in the brackets and "
  "_<number> or (<number>) behind. A file named any other way is not found. The demos folder that is read is "
  "the one beside the proxymod (defrag/demos) with every folder below it, eight levels deep at most. Names are "
  "printed relative to demos/, the way demo and demo_showline take them; one with a space in it is put in quotes "
  "on the one-line output."
)

E(name="bestdemo", kind="command", group="console",
  usage=["bestdemo", "bestdemo <command>"],
  summary="Your fastest demo on the loaded map in the physics in use.",
  sections=[
    ("Information",
     "Looks through the demos folder and its subfolders for your fastest run on the map that is loaded, in the "
     "physics you are in (vq3 or cpm; online mdf and offline df demos both count, fastcaps and freestyle demos "
     "do not).\n\n"
     "bestdemo prints its name and puts it into the cvar mdd_bestdemo.\n"
     "bestdemo <command> runs <command> with the demo as its last argument instead of printing it: "
     "bestdemo demo_showline is demo_showline \"<your best demo>\". Nothing is run if there is no demo.\n\n"
     "The folder is read again every time, so a run you have just finished counts as soon as its demo is saved."),
    ("Who you are",
     "The player name in the demo's file name has to be yours: mdd_demos_runner if it is set, otherwise "
     "defrag's df_name, otherwise your name without colour codes. Upper and lower case are the same; the "
     "country is ignored."),
    ("Notes", DEMO_NAME_NOTE + "\n\nA demo recorded with a route (<map>.<route>[...]) is not a run of <map> "
     "here. mdd_bestdemo is emptied when a map loads and filled when bestdemo runs."),
  ],
  examples=[
    ("bestdemo", "Print the name of your fastest demo here."),
    ("bind F5 \"bestdemo demo_showline\"", "One key that shows the path line of your best run, and hides it again on the next press."),
    ("bestdemo demo", "Watch it."),
    ("bestdemo; varCommand echo $mdd_bestdemo", "The same name through the cvar, for defrag's varCommand."),
  ],
  related=["getdemos", "mdd_demos_runner", "match", "clipboard"])

E(name="getdemos", kind="command", group="console",
  usage=["getdemos", "getdemos [map=<m>] [runner=<r>] [physics=<p>] [dir=<d>] [all] [list|string]"],
  summary="Finds demos by map, runner, physics and folder; by default the fastest of every runner on this map.",
  sections=[
    ("Information",
     "Without arguments: the fastest demo of every runner on the loaded map in the physics in use, fastest "
     "first. Any of these narrow or widen it, in any order and any mix:\n\n"
     "map=<m>       the map. Left out: the loaded map. map=* is every map.\n"
     "runner=<r>    the player name as the demo's file name has it. runner=me is you (see bestdemo).\n"
     "physics=<p>   vq3 or cpm: runs, online and offline. Or what the demo has in brackets, with or without "
     "the m of an online demo: df.vq3, mdf.cpm, fc.vq3.2, vq3.1, fs.vq3. Left out: the physics in use. "
     "physics=* is any.\n"
     "dir=<d>       a folder below demos/, by its path (old/packs) or just its name (packs), with everything in "
     "it. dir=. is demos/ itself without its subfolders. Left out: everywhere.\n"
     "all           every demo that fits instead of each runner's fastest. Also lists demos that have a "
     "title instead of a time (freestyle), behind the timed ones.\n"
     "list          one name per line.\n"
     "string        all names on one line, separated by spaces. The default.\n\n"
     "m= r= p= d= are short for the four."),
    ("Values",
     "A value has to be the whole name: map=run1 is not run10. * stands for any characters: map=run*, "
     "runner=kai*, dir=*pack*. Upper and lower case are the same. A value with a space in it needs the whole "
     "argument in quotes - \"dir=_not kairos\" - or a * in place of the space."),
    ("Output",
     "With several maps the demos are sorted by map, then by time. The one-line output is meant to be used again "
     "as arguments; if it would be longer than 500 characters - the console's input line holds 512 - the names "
     "are printed as a list instead. At most 2000 names are printed."),
    ("Notes", DEMO_NAME_NOTE + "\n\n\"Fastest of every runner\" goes by the name alone: the same player under "
     "two names is two runners, and an online and an offline demo of one name are one."),
  ],
  examples=[
    ("getdemos", "Everyone's best on this map, as one line."),
    ("getdemos list", "The same, one per line."),
    ("getdemos runner=me all list", "All of your runs here, fastest first."),
    ("getdemos physics=cpm", "This map's cpm demos while you are in vq3."),
    ("getdemos map=* runner=me dir=tricks", "Your best on every map, from demos/tricks only."),
    ("getdemos map=run* physics=* runner=w00dy all", "Every demo of one player on the maps starting with run."),
    ("clipboard \"getdemos runner=me all list\"", "The list on the Windows clipboard."),
  ],
  related=["bestdemo", "mdd_demos_runner", "match", "clipboard", "grep"])

E(name="mdd_demos_runner", kind="cvar", group="console", default="",
  usage=["mdd_demos_runner <name>"],
  summary="The player name bestdemo and runner=me look for in demo file names.",
  sections=[("Information",
             "Empty, the default: defrag's df_name is used, and if that is empty too, your name without colour "
             "codes. Set it if your demos carry another name. * stands for any characters, so several "
             "spellings can be covered at once; bestdemo then takes the fastest of all of them.")],
  examples=[("mdd_demos_runner kai*", "Demos saved as kairos, kai and kairxs are all yours."),
            ("mdd_demos_runner \"\"", "Back to df_name.")],
  related=["bestdemo", "getdemos"])

E(name="match", kind="command", group="console",
  usage=["match \"<command>\" \"<text>\"", "match \"<command>\" \"<text>\" <file>"],
  summary="Runs a command and prints where a text is found in its output; * is the only wildcard.",
  sections=[
    ("Information",
     "grep without the regex. Runs <command>, looks for <text> in every line it printed, and prints each find on "
     "a line of its own, followed by a count. The text is searched as written; upper and lower case are the "
     "same.\n\n"
     "* stands for any characters, and it is the only special character. As with grep, what is printed is what "
     "the text covered, so the * is how a find is widened:\n"
     "\"weapon\"      prints weapon once for every place it occurs.\n"
     "\"*weapon*\"    prints the whole lines it occurs in.\n"
     "\"cg_*\"        prints from cg_ to the end of the line.\n"
     "\"weapon*\"     from weapon to the end of the line; \"*weapon\" from the start of the line to it.\n\n"
     "A * never reaches into another line. \\* is a real star.\n\n"
     "Both the command and the text go in double quotes. With a file name after the text the finds are written to "
     "that file in the defrag folder instead of printed (letters, digits, _ - . and /, ending in .txt or .log; "
     ".txt is added if there is no ending)."),
    ("Notes", CAPTURE_NOTE + "\n\nThe command's own output still scrolls through the console first. A double "
     "quote cannot be part of the text: the console ends the word there; use grep with \\x22 for that. At most "
     "2000 finds are printed; a file gets all of them."),
  ],
  examples=[
    ("match \"mapinfo\" \"*weapon*\"", "Whole lines of the map report that mention weapon."),
    ("match \"cvarlist\" \"*mouse*\"", "Every cvar line with mouse in it."),
    ("match \"getdemos map=* runner=me list\" \"*[mdf.cpm]*\"", "Your online cpm bests; the brackets are just text."),
    ("match \"cmdlist\" \"+mdd_*\" buttons.txt", "Every proxymod hold button into defrag/buttons.txt."),
  ],
  related=["grep", "clipboard", "mdd_search", "getdemos"])


# --------------------------------------------------------------------------------------------- the engine fork
ENGINE_NOTE = (
  "This is part of the engine, not of the proxymod: it needs the oDFe build from the fork justkairos/oDFe "
  "(branch all-kairos-upgrades) and works with any cgame."
)

E(name="savevars", kind="command", group="engine",
  usage=["savevars <name or pattern> <filename>"],
  summary="Saves the cvars that match a name or pattern to a config file.",
  sections=[
    ("Information",
     "Writes every variable whose name matches to <filename> in the mod folder, as a config that sets them again "
     "when it is run with exec. * in the pattern stands for any characters, ? for one. .cfg is added if the name "
     "has no ending.\n\n"
     "Nothing is written, and no file is replaced, when nothing matches. A variable that is read only, or whose "
     "value a config could not hold (a quote or a line break in it), is skipped and named. A value that is "
     "waiting for a restart is saved as the new value."),
    ("Notes", ENGINE_NOTE + "\n\nThis saves variables. For the output of a command use grep or match with a file "
     "name, or clipboard."),
  ],
  examples=[("savevars mdd_snap* snapvars.cfg", "All snap hud settings into defrag/snapvars.cfg."),
            ("savevars mdd_* proxymod", "Every proxymod cvar into proxymod.cfg."),
            ("exec snapvars", "Load them again.")],
  related=["grep", "match", "clipboard", "mdd_search"])

E(name="con_mouse", kind="cvar", group="engine", default="1",
  usage=["con_mouse <0|1|2>"],
  summary="Mouse pointer in the console: select, copy and paste text.",
  sections=[
    ("Information",
     "With the console open: drag with mouse1 to select text, double click for a word, Ctrl+C or mouse2 to copy "
     "the selection, mouse2 without a selection or mouse3 to paste.\n\n"
     "0: off.\n1: on.\n2: on, and a selection is copied as soon as the button is released."),
    ("Notes", ENGINE_NOTE),
  ],
  examples=[("con_mouse 2", "Select to copy.")],
  related=["con_paste_newline", "clipboard"])

E(name="con_paste_newline", kind="cvar", group="engine", default="0",
  usage=["con_paste_newline <0|1>"],
  summary="Pasting several lines into the console enters each of them.",
  sections=[
    ("Information",
     "0: only the first line of the clipboard is pasted.\n"
     "1: every line is pasted and entered, as if Enter was pressed after each. A line that does not start with "
     "/ or \\ gets Tab pressed first, which makes it a command. A last line without a line break at its end is "
     "left in the input line."),
    ("Notes", ENGINE_NOTE),
  ],
  examples=[("con_paste_newline 1", "Paste a whole list of binds or settings at once.")],
  related=["con_mouse", "savevars"])

E(name="demo_showline", kind="command", group="engine",
  usage=["demo_showline <demo>", "demo_showline", "demo_showline 0"],
  summary="Draws the path a demo's player took, in the map you are playing.",
  sections=[
    ("Information",
     "demo_showline <demo>   loads the path of the demo's recording player and draws it. The name is relative "
     "to demos/. The same demo again removes just that line. Up to 16 lines can be shown at once.\n"
     "demo_showline          lists the loaded lines.\n"
     "demo_showline 0        (or \"\") removes every line, as demo_clearlines does.\n\n"
     "The demo has to be of the map that is loaded. By default the line is coloured by speed, blue for slow to "
     "red for fast."),
    ("Settings",
     "demo_lineGradient 1    colour by speed; 0: one colour per line.\n"
     "demo_lineColor \"\"     the colour when the gradient is off, as RRGGBB hex; empty: a different one per line.\n"
     "demo_lineWidth 2       width in game units.\n"
     "demo_lineAlpha 0.8     opacity, 0 to 1.\n"
     "demo_lineXray 0        1: drawn through walls.\n"
     "demo_lineOffset -20    height relative to the player origin; -24 is the feet.\n"
     "demo_lineSpeedMax 0    the speed shown as red; 0: the top speed of the loaded lines.\n"
     "demo_lineDistance 0    lines further away than this are not drawn; 0: no limit."),
    ("Notes", ENGINE_NOTE),
  ],
  examples=[("bind F5 \"bestdemo demo_showline\"", "Toggle the line of your best run on this map (bestdemo is the proxymod's)."),
            ("demo_showline \"tricks/run1[df.vq3]00.09.900(kairos.AMERICA).dm_68\"", "A demo from a subfolder."),
            ("demo_clearlines", "Remove all lines.")],
  related=["demo_clearlines", "bestdemo", "getdemos"])

E(name="demo_clearlines", kind="command", group="engine",
  usage=["demo_clearlines"],
  summary="Removes every line drawn by demo_showline.",
  sections=[("Information", "Unloads all demo path lines."), ("Notes", ENGINE_NOTE)],
  examples=[("demo_clearlines", "Remove all lines.")],
  related=["demo_showline"])

E(name="ent_info", kind="cvar+button", group="engine", default="0",
  usage=["ent_info <0|1>", "+ent_info"],
  summary="Inspects the map entity under the crosshair.",
  sections=[
    ("Information",
     "1, or while +ent_info is held: the entity under the crosshair is outlined, lines are drawn to what it "
     "targets (cyan) and from what targets it (orange), and its keys and spawnflags are printed to the console.\n\n"
     "ent_info_show   the kinds of entity that are picked: triggers doors buttons movers targets spawns items "
     "lights misc (also: points brushes all). Default: all of those but lights.\n"
     "ent_info_help   1 (default): also prints what Radiant's entity definitions say about the class, its keys and "
     "all its spawnflags. 0: only the keys and the set spawnflags.\n"
     "r_renderPointEntities   draws a box around point entities of the kinds in ent_info_show, in Radiant's "
     "colours. 1: hidden by walls, 2: through walls. They are also drawn while ent_info is active."),
    ("Notes", ENGINE_NOTE),
  ],
  examples=[("bind i +ent_info", "Hold to see what the thing you are looking at is and what it is wired to."),
            ("ent_info_show \"triggers targets\"", "Only pick triggers and target_ entities.")],
  related=["r_renderTriggerBrushes", "mapinfo"])

E(name="r_renderTriggerBrushes", kind="cvar", group="engine", default="0",
  usage=["r_renderTriggerBrushes <0|1>", "r_renderClipBrushes <0|1>", "r_renderSlickSurfaces <0|1>",
         "r_renderNoimpactSurfaces <0|1|2>", "r_renderTriggerBrushesXray <0|1>"],
  summary="Draws triggers, clips, slick and noimpact surfaces, coloured by kind.",
  sections=[
    ("Information",
     "oDFe's overlays for what a map does not show, with the fork's colours:\n\n"
     "r_renderTriggerBrushes      triggers yellow; the ones (and the buttons) that start the timer green, the "
     "ones that stop it pink.\n"
     "r_renderClipBrushes         player clips red; weapon clips and full clips orange.\n"
     "r_renderSlickSurfaces       slick surfaces.\n"
     "r_renderNoimpactSurfaces    purple: solid faces with surfaceparm noimpact, the ones that swallow missiles "
     "without an explosion. 2: the sky as well.\n"
     "r_renderTriggerBrushesXray  the start and stop triggers and buttons through walls, whether or not "
     "r_renderTriggerBrushes is on.\n\n"
     "Each has a ...Shader cvar (default tcRenderShader) for the shader it is drawn with."),
    ("Notes", ENGINE_NOTE + " The first three cvars are oDFe's own; the colours by kind, the noimpact overlay and "
     "the xray cvar are the fork's."),
  ],
  examples=[("bind kp_slash \"toggle r_renderTriggerBrushes; toggle r_renderClipBrushes; toggle r_renderSlickSurfaces\"", "One key for all three."),
            ("r_renderTriggerBrushesXray 1", "Always see where the timer starts and stops."),
            ("r_renderNoimpactSurfaces 1", "Find the walls a rocket will not explode on.")],
  related=["ent_info", "mapinfo"])
