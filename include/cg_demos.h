#ifndef CG_DEMOS_H
#define CG_DEMOS_H

// getdemos [map=<m>] [runner=<r>] [physics=<p>] [dir=<d>] [all] [list|string]: demos by what their names say
void cmd_getdemos(void);

// bestdemo [<command>]: your fastest demo on this map in these physics; also put into the cvar mdd_bestdemo
void cmd_bestdemo(void);

void init_demos(void);

#endif // CG_DEMOS_H
