#ifndef CG_GREP_H
#define CG_GREP_H

// grep "<command>" r'<regex>' [<file>]: runs the command and prints (or saves) what the regex finds in its output
void cmd_grep(void);

// match "<command>" "<text>" [<file>]: the same with plain text, * as the only wildcard
void cmd_match(void);

#endif // CG_GREP_H
