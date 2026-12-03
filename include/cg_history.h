#ifndef CG_HISTORY_H
#define CG_HISTORY_H

// history [<count>] | #<n> | #<a>:<b> | <text> [<count>] | !<n>: the lines typed into the console, kept beyond the
// engine's own 32 and across sessions
void cmd_history(void);

void init_history(void);

// Every frame: twice a second, takes over what is new in the engine's history file.
void history_frame(void);

#endif // CG_HISTORY_H
