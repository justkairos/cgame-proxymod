/*
  history: the list kept beside the engine's q3history file.

  cg_history.c is compiled into this file with a stand-in file system (files held in memory) and a stand-in
  engine that keeps the last 32 lines and writes them the way Con_SaveHistory does. Checked: reading that format,
  taking over exactly the new lines however many arrive between two looks, entry numbers staying put when the
  oldest entries are dropped, the list surviving a restart, lines with a password staying out, and what the
  command prints for a count, a number, a range and a text.

  With a file name as its argument it reads that file as the engine's and prints the entries found in it.

  Build (from the repository root, after a native cmake build so that version.h exists):
    gcc -O2 -fsanitize=address,undefined -Iinclude -I<build dir> test/history/history_sim.c src/cg_search.c \
        src/q_shared.c src/q_math.c -lm -o history_sim
*/
#include "../../src/cg_history.c"

#include <stdarg.h>

// ---------------------------------------------------------------------------------------------- files

typedef struct
{
  char   name[64];
  char*  data;
  size_t len;
} file_t;

static file_t files[4];
static struct
{
  file_t* file;
  size_t  pos;
  int     mode;
} handles[8];

static file_t* get_file(char const* name, qboolean create)
{
  for (size_t i = 0; i < ARRAY_LEN(files); ++i)
    if (files[i].name[0] && !strcmp(files[i].name, name)) return &files[i];
  if (!create) return NULL;
  for (size_t i = 0; i < ARRAY_LEN(files); ++i)
    if (!files[i].name[0])
    {
      snprintf(files[i].name, sizeof(files[i].name), "%s", name);
      return &files[i];
    }
  return NULL;
}

int32_t trap_FS_FOpenFile(char const* path, fileHandle_t* f, fsMode_t mode)
{
  file_t* const file = get_file(path, mode != FS_READ);
  *f                 = 0;
  if (!file) return -1;
  if (mode == FS_WRITE)
  {
    free(file->data);
    file->data = NULL;
    file->len  = 0;
  }
  for (int i = 1; i < (int)ARRAY_LEN(handles); ++i)
    if (!handles[i].file)
    {
      handles[i].file = file;
      handles[i].pos  = 0;
      handles[i].mode = mode;
      *f              = i;
      return (int32_t)file->len;
    }
  return -1;
}

void trap_FS_Read(void* buffer, int32_t len, fileHandle_t f)
{
  memcpy(buffer, handles[f].file->data + handles[f].pos, (size_t)len);
  handles[f].pos += (size_t)len;
}

void trap_FS_Write(void const* buffer, int32_t len, fileHandle_t f)
{
  file_t* const file = handles[f].file;
  file->data         = realloc(file->data, file->len + (size_t)len + 1);
  memcpy(file->data + file->len, buffer, (size_t)len);
  file->len += (size_t)len;
  file->data[file->len] = 0;
}

void trap_FS_FCloseFile(fileHandle_t f)
{
  handles[f].file = NULL;
}

// ---------------------------------------------------------------------------------------------- engine

static char    printed[65536];
static char    sent[1024];
static int32_t clock_ms = 1000;
static char    args[4][HISTORY_TEXT];
static int32_t argc_now;

void trap_Print(char const* text)
{
  strncat(printed, text, sizeof(printed) - strlen(printed) - 1);
}
void trap_SendConsoleCommand(char const* text)
{
  snprintf(sent, sizeof(sent), "%s", text);
}
void trap_Cvar_VariableStringBuffer(char const* name, char* buffer, int32_t size) // cg_search.c wants it
{
  (void)name;
  if (size > 0) buffer[0] = 0;
}
int32_t trap_Milliseconds(void)
{
  return clock_ms;
}
int32_t trap_Argc(void)
{
  return argc_now;
}
void trap_Argv(int32_t n, char* buffer, int32_t len)
{
  snprintf(buffer, (size_t)len, "%s", n < argc_now ? args[n] : "");
}

// Con_SaveField + Con_SaveHistory
#define RING 32
static char    ring[RING][HISTORY_TEXT];
static int32_t ring_next;

static void type_line(char const* text)
{
  if (ring_next > 0 && !strcmp(ring[(ring_next - 1) % RING], text)) return; // no duplicates in a row
  snprintf(ring[ring_next % RING], HISTORY_TEXT, "%s", text);
  ++ring_next;
  fileHandle_t f;
  trap_FS_FOpenFile(ENGINE_FILE, &f, FS_WRITE);
  int32_t i = (ring_next - 1 + RING) % RING;
  do
  {
    if (ring[i][0])
    {
      char      line[HISTORY_TEXT + 32];
      int const n =
        snprintf(line, sizeof(line), "%d %d %d %s ", (int)strlen(ring[i]), 0, (int)strlen(ring[i]), ring[i]);
      trap_FS_Write(line, n, f);
    }
    i = (i - 1 + RING) % RING;
  } while (i != (ring_next - 1 + RING) % RING);
  trap_FS_FCloseFile(f);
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

static void command(int32_t n, ...)
{
  va_list ap;
  va_start(ap, n);
  argc_now = n + 1;
  snprintf(args[0], HISTORY_TEXT, "history");
  for (int32_t i = 1; i <= n; ++i) snprintf(args[i], HISTORY_TEXT, "%s", va_arg(ap, char const*));
  va_end(ap);
  printed[0] = 0;
  sent[0]    = 0;
  cmd_history();
}

static int32_t lines_printed(void)
{
  int32_t n = 0;
  for (char const* p = printed; *p; ++p) n += *p == '\n';
  return n;
}

static void poll(void)
{
  clock_ms += HISTORY_POLL;
  history_frame();
}

// forget everything in memory, as a new session would: the files stay
static void restart(void)
{
  for (int32_t i = 0; i < count; ++i) free(nth(i)->text);
  first = count = file_lines = 0;
  next_number                = 1;
  loaded = synced_once = qfalse;
  last_poll            = 0;
}

int main(int argc, char** argv)
{
  if (argc > 1)
  {
    // a real q3history: show what is read out of it
    FILE* const in = fopen(argv[1], "rb");
    if (!in) return 2;
    static char  buf[1 << 20];
    size_t const n = fread(buf, 1, sizeof(buf) - 1, in);
    fclose(in);
    fileHandle_t f;
    trap_FS_FOpenFile(ENGINE_FILE, &f, FS_WRITE);
    trap_FS_Write(buf, (int32_t)n, f);
    trap_FS_FCloseFile(f);
    init_history();
    poll();
    command(1, "100");
    printf("%i entries read from %zu bytes\n%s", count, n, printed);
    return 0;
  }

  // lines that were there before the first look: taken over in order, without a time
  type_line("\\one");
  type_line("\\two");
  type_line("\\three");
  init_history();
  poll();
  check(count == 3, "3 lines taken over at the start, got %i", count);
  check(!strcmp(nth(0)->text, "\\one") && !strcmp(nth(2)->text, "\\three"), "order oldest to newest");
  check(nth(0)->when == 0 && nth(0)->number == 1 && nth(2)->number == 3, "numbers 1..3, no time");

  // one at a time, several between two looks, none
  type_line("\\four");
  poll();
  check(count == 4 && newest(0)->number == 4 && newest(0)->when != 0, "one new line, with a time");
  type_line("\\five");
  type_line("\\six");
  type_line("\\seven");
  poll();
  check(count == 7 && !strcmp(newest(0)->text, "\\seven") && !strcmp(newest(2)->text, "\\five"), "three at once");
  poll();
  poll();
  check(count == 7, "nothing new, nothing added (%i)", count);

  // the same line again later is a new entry; twice in a row is one (the engine drops it)
  type_line("\\four");
  type_line("\\four");
  poll();
  check(count == 8 && newest(0)->number == 8, "a repeated line counts once per time it was entered");

  // more lines than the engine keeps between two looks: its 32 are all we can get
  for (int32_t i = 0; i < 40; ++i) type_line(vaf("\\burst %i", i));
  poll();
  check(count == 8 + 32, "a burst of 40 leaves the 32 the engine kept (%i)", count - 8);
  check(!strcmp(newest(0)->text, "\\burst 39") && !strcmp(newest(31)->text, "\\burst 8"), "and they are the last 32");

  // every line up to and past the limit, looked at every time
  int32_t const before = newest(0)->number;
  for (int32_t i = 0; i < 3000; ++i)
  {
    type_line(vaf("\\line %i", i));
    if (i % 3 == 0) poll();
  }
  poll();
  check(count == HISTORY_KEEP, "the list stops at %i entries (%i)", HISTORY_KEEP, count);
  check(
    newest(0)->number == before + 3000, "numbers went on rising: %i, expected %i", newest(0)->number, before + 3000);
  check(!strcmp(newest(0)->text, "\\line 2999"), "newest is the last line typed");
  check(nth(0)->number == newest(0)->number - HISTORY_KEEP + 1, "the oldest kept entry kept its number");
  qboolean in_order = qtrue;
  for (int32_t i = 1; i < count; ++i) in_order = in_order && nth(i)->number == nth(i - 1)->number + 1;
  check(in_order, "no entry number missing or doubled");

  // a password never gets in, and does not stop later lines from being found
  int32_t const n0 = count ? newest(0)->number : 0;
  type_line("\\rconpassword hunter2");
  poll();
  type_line("\\after the secret");
  type_line("\\set g_Password x");
  type_line("\\and after that");
  poll();
  check(newest(0)->number == n0 + 2, "two lines recorded around two secret ones (%i)", newest(0)->number - n0);
  check(
    !strcmp(newest(0)->text, "\\and after that") && !strcmp(newest(1)->text, "\\after the secret"), "the right two");
  file_t const* const ours = get_file(HISTORY_FILE, qfalse);
  check(ours && !strstr(ours->data, "hunter2"), "the password is not in our file");

  // a restart: the list comes back from our file and nothing is taken twice
  int32_t const last = newest(0)->number, kept = count;
  restart();
  init_history();
  check(
    count == kept && newest(0)->number == last,
    "restart: %i entries up to %i, had %i up to %i",
    count,
    newest(0)->number,
    kept,
    last);
  poll();
  check(count == kept && newest(0)->number == last, "restart: the engine's lines are not added again");
  type_line("\\first of the new session");
  poll();
  check(newest(0)->number == last + 1 && count == kept, "restart: the next line gets the next number");

  // the command
  command(0);
  check(lines_printed() == HISTORY_DEFAULT, "history: %i lines, got %i", HISTORY_DEFAULT, lines_printed());
  check(strstr(printed, "first of the new session") != NULL, "history: the newest line is in it");
  command(1, "0");
  check(lines_printed() == HISTORY_DEFAULT, "history 0: %i lines", lines_printed());
  command(1, "7");
  check(lines_printed() == 7, "history 7: %i lines", lines_printed());
  command(1, "5000");
  check(lines_printed() == HISTORY_MOST, "history 5000: capped at %i, got %i", HISTORY_MOST, lines_printed());

  int32_t const newest_number = newest(0)->number;
  command(1, vaf("#%i", newest_number - 3));
  check(lines_printed() == 1 && strstr(printed, vaf("%6i", newest_number - 3)), "history #n: that one entry");
  command(1, vaf("#%i:%i", newest_number - 9, newest_number));
  check(lines_printed() == 10, "history #a:b: 10 lines, got %i", lines_printed());
  command(1, vaf("#%i:%i", newest_number, newest_number - 9));
  check(lines_printed() == 10, "history #b:a: the same 10, got %i", lines_printed());
  command(1, "#-3:");
  check(lines_printed() == 3 && strstr(printed, "first of the new session"), "history #-3: the last three");
  command(1, "#-1");
  check(lines_printed() == 1 && strstr(printed, "first of the new session"), "history #-1: the newest");
  command(1, "#:");
  check(
    lines_printed() == HISTORY_MOST + 1,
    "history #: (everything): %i lines and a note, got %i",
    HISTORY_MOST,
    lines_printed());
  command(1, "#1");
  check(lines_printed() == 1 && strstr(printed, "nothing in that range"), "history #1: long gone, says what is kept");
  command(1, "#x");
  check(strstr(printed, "history ^7[<count>]") != NULL, "history #x: the usage");

  command(1, "secret");
  check(lines_printed() == 1 && strstr(printed, "after the secret"), "history secret: the one line with it");
  command(1, "SECRET");
  check(lines_printed() == 1, "history SECRET: case does not matter");
  command(2, "line 29?9", "3");
  check(
    lines_printed() == 3 && strstr(printed, "line 2999") && strstr(printed, "line 2979"),
    "history \"line 29?9\" 3: wildcards and a count");
  command(1, "no such thing");
  check(strstr(printed, "no entry contains") != NULL, "history <text>: nothing found says so");

  command(1, vaf("!%i", newest_number));
  check(!strcmp(sent, "first of the new session\n"), "history !n runs the line without its slash: '%s'", sent);
  type_line("just chatting");
  type_line(vaf("\\history !%i", newest_number));
  poll();
  command(1, "!-2");
  check(!sent[0] && strstr(printed, "was not a command"), "history !n: a chat line is not run");
  command(1, "!-1");
  check(!sent[0] && strstr(printed, "runs an entry itself"), "history !n: an entry that runs an entry is not run");

  // colour codes in a line are shown, not obeyed
  type_line("\\echo ^1red ^^ ^");
  poll();
  command(1, "#-1");
  check(strstr(printed, "\\echo ^^71red ^^^7 ^\n") != NULL, "colour codes are shown as typed: %s", printed);

  // the longest line the console takes, all colour codes
  {
    char longest[HISTORY_TEXT];
    longest[0] = '\\';
    for (int32_t i = 1; i < HISTORY_TEXT - 1; ++i) longest[i] = i & 1 ? '^' : '1';
    longest[HISTORY_TEXT - 1] = 0;
    type_line(longest);
    poll();
    command(1, "#-1");
    check(
      lines_printed() == 1 && strlen(printed) > 2 * HISTORY_TEXT,
      "a line of %i characters is printed whole",
      HISTORY_TEXT - 1);
  }

  // a file that is not the engine's format, and none at all
  restart();
  file_t* const eng = get_file(ENGINE_FILE, qfalse);
  free(eng->data);
  eng->data = strdup("this is not a history file");
  eng->len  = strlen(eng->data);
  init_history();
  int32_t const c = count;
  poll();
  check(count == c, "a file in another format adds nothing");

  printf("%i checks, %i failed\n", checks, failed);
  return failed != 0;
}
