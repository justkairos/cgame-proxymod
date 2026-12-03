/*
  ==============================
  history [<count>]          the last <count> lines typed into the console (25 without a count, 100 at most)
  history #<n>               entry <n>
  history #<a>:<b>           entries <a> to <b>; either end may be left out, a negative number counts from the end
  history <text> [<count>]   the last entries that contain <text> (* and ? are wildcards)
  history !<n>               runs entry <n> again

  The engine keeps what was typed, but only the last 32 lines, and a cgame can't ask it for them. It does write
  them to the file q3history in the mod folder every time a line is entered:
      <cursor> <scroll> <length> <text> <cursor> <scroll> <length> <text> ...        newest first
  That file is read twice a second and whatever is new in it is appended to a list of our own, which is kept
  in mdd_history.txt (number, time, text; one entry per line) and so outlives the engine's 32 lines and the
  session. Entry numbers are never reused: when the oldest entries are dropped the rest keep theirs.

  What is new is found by laying the engine's list over the end of ours: the fewest leading (newest) engine
  lines are taken as new such that all the rest agree with our newest entries. A history that repeats itself
  with a period can hide a line that way; nothing else can go wrong with it.

  Lines that mention a password are not recorded.
  ==============================
*/
#include "cg_history.h"

#include "cg_local.h"
#include "cg_search.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define HISTORY_FILE    "mdd_history.txt"
#define HISTORY_MAGIC   "// kairos' freestyle tools: console history (number, time, line)"
#define ENGINE_FILE     "q3history"
#define ENGINE_MAX      64   // lines read from the engine's file; engines keep 32
#define HISTORY_KEEP    2000 // entries kept
#define HISTORY_SLACK   500  // entries the file may run over that before it is rewritten
#define HISTORY_TEXT    512  // MAX_EDIT_LINE
#define HISTORY_POLL    500  // ms between looks at the engine's file
#define HISTORY_DEFAULT 25
#define HISTORY_MOST    100

typedef struct
{
  int32_t number;
  int64_t when; // time(), 0 = not known (the line was already in the engine's file when we first looked)
  char*   text;
} entry_t;

static entry_t  entries[HISTORY_KEEP]; // a ring: the oldest is at `first`
static int32_t  first, count;
static int32_t  next_number = 1;
static int32_t  file_lines; // entries the file holds, to know when it is due for a rewrite
static qboolean loaded;
static qboolean synced_once;
static int32_t  last_poll;

static void print(char const* text)
{
  trap_Print(text);
}

static entry_t* nth(int32_t i) // 0 = oldest
{
  return &entries[(first + i) % HISTORY_KEEP];
}

static entry_t* newest(int32_t i) // 0 = newest
{
  return nth(count - 1 - i);
}

static char* copy_text(char const* text)
{
  size_t const n = strlen(text);
  char* const  s = malloc(n + 1);
  if (s) memcpy(s, text, n + 1);
  return s;
}

static void push(int32_t number, int64_t when, char const* text)
{
  char* const s = copy_text(text);
  if (!s) return;
  if (count == HISTORY_KEEP)
  {
    free(entries[first].text);
    first = (first + 1) % HISTORY_KEEP;
    --count;
  }
  entry_t* const e = nth(count++);
  e->number        = number;
  e->when          = when;
  e->text          = s;
  if (number >= next_number) next_number = number + 1;
}

//
// our file
//

static void write_entry(fileHandle_t f, entry_t const* e)
{
  char      line[HISTORY_TEXT + 64];
  int const n = snprintf(line, sizeof(line), "%i\t%lld\t%s\n", e->number, (long long)e->when, e->text);
  if (n > 0) trap_FS_Write(line, n < (int)sizeof(line) ? n : (int)sizeof(line) - 1, f);
}

static void rewrite_file(void)
{
  fileHandle_t f;
  if (trap_FS_FOpenFile(HISTORY_FILE, &f, FS_WRITE) < 0) return;
  trap_FS_Write(HISTORY_MAGIC "\n", (int32_t)strlen(HISTORY_MAGIC "\n"), f);
  for (int32_t i = 0; i < count; ++i) write_entry(f, nth(i));
  trap_FS_FCloseFile(f);
  file_lines = count;
}

static void append_file(int32_t from) // entries from index `from` on are new
{
  if (file_lines == 0 || file_lines + (count - from) > HISTORY_KEEP + HISTORY_SLACK)
  {
    rewrite_file();
    return;
  }
  fileHandle_t f;
  if (trap_FS_FOpenFile(HISTORY_FILE, &f, FS_APPEND) < 0) return;
  for (int32_t i = from; i < count; ++i) write_entry(f, nth(i));
  trap_FS_FCloseFile(f);
  file_lines += count - from;
}

static char* read_file(char const* name, int32_t most)
{
  fileHandle_t  f;
  int32_t const len = trap_FS_FOpenFile(name, &f, FS_READ);
  if (len < 0) return NULL;
  if (len == 0 || len > most)
  {
    trap_FS_FCloseFile(f);
    return NULL;
  }
  char* const buf = malloc((size_t)len + 1);
  if (buf)
  {
    trap_FS_Read(buf, len, f);
    buf[len] = 0;
  }
  trap_FS_FCloseFile(f);
  return buf;
}

static void load(void)
{
  loaded          = qtrue;
  char* const buf = read_file(HISTORY_FILE, 8 * 1024 * 1024);
  if (!buf) return;

  qboolean head = qtrue;
  for (char* line = buf; line;)
  {
    char* const end = strchr(line, '\n');
    if (end) *end = 0;
    size_t const n = strlen(line);
    if (n && line[n - 1] == '\r') line[n - 1] = 0;
    if (head)
    {
      head = qfalse;
      if (strcmp(line, HISTORY_MAGIC)) break; // not our file
    }
    else if (*line)
    {
      // number <tab> time <tab> text
      char*         p      = line;
      int32_t const number = (int32_t)strtol(p, &p, 10);
      if (*p == '\t')
      {
        int64_t const when = (int64_t)strtoll(p + 1, &p, 10);
        if (*p == '\t' && number > 0 && p[1])
        {
          push(number, when, p + 1);
          ++file_lines;
        }
      }
    }
    line = end ? end + 1 : NULL;
  }
  free(buf);
  if (file_lines > HISTORY_KEEP + HISTORY_SLACK) rewrite_file();
}

//
// the engine's file
//

// Parses q3history into texts[], newest first. Returns how many.
static int32_t parse_engine(char const* buf, char texts[][HISTORY_TEXT], int32_t most)
{
  int32_t     n = 0;
  char const* p = buf;
  while (n < most)
  {
    // cursor, scroll, length
    long value[3];
    int  i;
    for (i = 0; i < 3; ++i)
    {
      while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') ++p;
      if (!isdigit((unsigned char)*p)) break;
      char* end;
      value[i] = strtol(p, &end, 10);
      p        = end;
    }
    if (i < 3) break;
    if (*p != ' ') break;
    ++p;
    long const len = value[2];
    if (len <= 0 || len >= HISTORY_TEXT || (long)strlen(p) < len) break; // cut off or not this format
    memcpy(texts[n], p, (size_t)len);
    texts[n][len] = 0;
    p += len;
    ++n;
  }
  return n;
}

// Is that a line better not kept for good?
static qboolean secret(char const* text)
{
  static char const word[] = "password";
  for (char const* p = text; *p; ++p)
  {
    size_t i = 0;
    while (word[i] && tolower((unsigned char)p[i]) == word[i]) ++i;
    if (!word[i]) return qtrue;
  }
  return qfalse;
}

// How many of the engine's newest lines are not in our list yet: the fewest such that every line after them
// equals our entries, newest to oldest, for as far as both go.
static int32_t new_lines(char texts[][HISTORY_TEXT], int32_t n)
{
  if (!count) return n; // nothing of ours to lay them over
  for (int32_t k = 0; k < n; ++k)
  {
    qboolean same = qtrue;
    for (int32_t i = 0; k + i < n && i < count && same; ++i) same = !strcmp(texts[k + i], newest(i)->text);
    if (same) return k;
  }
  return n;
}

static void sync(void)
{
  if (!loaded) load();
  char* const buf = read_file(ENGINE_FILE, 1024 * 1024);
  if (!buf) return;

  static char   texts[ENGINE_MAX][HISTORY_TEXT];
  int32_t const n = parse_engine(buf, texts, ENGINE_MAX);
  free(buf);

  // Lines the engine's file holds that were typed with a password are skipped in the comparison as well as in
  // the list, or they would stand between it and ours forever.
  int32_t kept = 0;
  for (int32_t i = 0; i < n; ++i)
    if (!secret(texts[i]))
    {
      if (kept != i) memcpy(texts[kept], texts[i], HISTORY_TEXT);
      ++kept;
    }

  int32_t const fresh = new_lines(texts, kept);
  if (fresh > 0)
  {
    // what was there before we ever looked has no time we know of
    int64_t const when = synced_once ? (int64_t)time(NULL) : 0;
    int32_t const from = count + fresh > HISTORY_KEEP ? HISTORY_KEEP - fresh : count;
    for (int32_t i = fresh - 1; i >= 0; --i) push(next_number, when, texts[i]);
    append_file(from < 0 ? 0 : from);
  }
  synced_once = qtrue;
}

void init_history(void)
{
  if (!loaded) load();
}

void history_frame(void)
{
  int32_t const now = trap_Milliseconds();
  if (last_poll && now - last_poll < HISTORY_POLL && now >= last_poll) return;
  last_poll = now ? now : 1;
  sync();
}

//
// the command
//

static void show(entry_t const* e, int64_t today)
{
  char stamp[32] = "           ";
  if (e->when)
  {
    time_t const     t  = (time_t)e->when;
    struct tm const* tm = localtime(&t);
    if (tm)
    {
      // the time for today's lines, the date as well for older ones
      if (e->when >= today)
        snprintf(stamp, sizeof(stamp), "      %02i:%02i", tm->tm_hour, tm->tm_min);
      else
        snprintf(stamp, sizeof(stamp), "%02i-%02i %02i:%02i", tm->tm_mon + 1, tm->tm_mday, tm->tm_hour, tm->tm_min);
    }
  }
  // A line that holds colour codes is shown as it was typed, not coloured by them: "^1" printed as "^" "^7" "1"
  // comes out as the two characters, in white. (The console drops the code, so a copy of the output is the
  // original text again.)
  char   plain[HISTORY_TEXT * 3 + 1];
  size_t n = 0;
  for (char const* p = e->text; *p && n + 4 < sizeof(plain); ++p)
  {
    plain[n++] = *p;
    if (*p == '^' && p[1] && p[1] != '^')
    {
      plain[n++] = '^';
      plain[n++] = '7';
    }
  }
  plain[n] = 0;
  char line[sizeof(plain) + 64]; // longer than vaf's buffer can be
  snprintf(line, sizeof(line), "^3%6i  ^5%s  ^7%s\n", e->number, stamp, plain);
  print(line);
}

static int64_t start_of_today(void)
{
  time_t const     now = time(NULL);
  struct tm const* tm  = localtime(&now);
  if (!tm) return 0;
  struct tm day = *tm;
  day.tm_hour = day.tm_min = day.tm_sec = 0;
  return (int64_t)mktime(&day);
}

// index of the entry with that number, -1 if it is not (or no longer) there
static int32_t find(int32_t number)
{
  if (!count) return -1;
  // numbers rise by one almost everywhere: guess, then walk
  int32_t i = number - nth(0)->number;
  if (i < 0) return -1;
  if (i >= count) i = count - 1;
  while (i > 0 && nth(i)->number > number) --i;
  while (i < count - 1 && nth(i)->number < number) ++i;
  return nth(i)->number == number ? i : -1;
}

// "-3" counts from the newest entry (-1), anything else is an entry number
static int32_t resolve(long value)
{
  if (value < 0) return count ? newest(0)->number + 1 + (int32_t)value : 0;
  return (int32_t)value;
}

static qboolean is_number(char const* s)
{
  if (*s == '-') ++s;
  if (!*s) return qfalse;
  for (; *s; ++s)
    if (!isdigit((unsigned char)*s)) return qfalse;
  return qtrue;
}

static qboolean contains(char const* text, char const* what)
{
  if (strchr(what, '*') || strchr(what, '?'))
  {
    char pattern[HISTORY_TEXT + 4];
    snprintf(pattern, sizeof(pattern), "*%s*", what);
    return glob_match(pattern, text);
  }
  size_t const n = strlen(what);
  for (char const* p = text; *p; ++p)
  {
    size_t i = 0;
    while (i < n && tolower((unsigned char)p[i]) == tolower((unsigned char)what[i])) ++i;
    if (i == n) return qtrue;
  }
  return qfalse;
}

static void usage(void)
{
  print(
    "^3history ^7[<count>]          the last <count> console lines (25; 100 at most)\n"
    "^3history ^7#<n>               entry <n>\n"
    "^3history ^7#<a>:<b>           entries <a> to <b>; #<a>: and #:<b> work, -1 is the newest\n"
    "^3history ^7<text> [<count>]   the last entries containing <text> (* and ? are wildcards)\n"
    "^3history ^7!<n>               run entry <n> again\n");
}

static void run_again(char const* arg)
{
  if (*arg == '#') ++arg;
  if (!is_number(arg))
  {
    usage();
    return;
  }
  int32_t const number = resolve(strtol(arg, NULL, 10));
  int32_t const i      = find(number);
  if (i < 0)
  {
    print(vaf("^3history: there is no entry %i\n", number));
    return;
  }
  char const* text = nth(i)->text;
  if (*text != '\\' && *text != '/')
  {
    print(vaf("^3history: entry %i was not a command: ^7%s\n", number, text));
    return;
  }
  ++text;
  if (!Q_stricmpn(text, "history", 7) && strchr(text, '!'))
  {
    print(vaf("^3history: entry %i runs an entry itself, not doing that\n", number));
    return;
  }
  print(vaf("^3history: running %i: ^7%s\n", number, text));
  trap_SendConsoleCommand(vaf("%s\n", text));
}

void cmd_history(void)
{
  sync();
  int32_t const argc = trap_Argc();
  char          arg[HISTORY_TEXT];
  arg[0] = 0;
  if (argc > 1) trap_Argv(1, arg, sizeof(arg));

  if (!Q_stricmp(arg, "help") || !strcmp(arg, "?"))
  {
    usage();
    return;
  }
  if (!count)
  {
    print("^3history: nothing recorded yet (the engine's q3history file was not found or is empty)\n");
    return;
  }
  if (arg[0] == '!')
  {
    run_again(arg + 1);
    return;
  }

  int64_t const today = start_of_today();

  if (arg[0] == '#')
  {
    // one entry, or a range
    char*       colon = strchr(arg + 1, ':');
    int32_t     a, b;
    char const* sa = arg + 1;
    if (colon)
    {
      *colon               = 0;
      char const* const sb = colon + 1;
      if ((*sa && !is_number(sa)) || (*sb && !is_number(sb)))
      {
        usage();
        return;
      }
      a = *sa ? resolve(strtol(sa, NULL, 10)) : nth(0)->number;
      b = *sb ? resolve(strtol(sb, NULL, 10)) : newest(0)->number;
    }
    else
    {
      if (!is_number(sa))
      {
        usage();
        return;
      }
      a = b = resolve(strtol(sa, NULL, 10));
    }
    if (a > b)
    {
      int32_t const t = a;
      a               = b;
      b               = t;
    }
    int32_t shown = 0, skipped = 0;
    for (int32_t i = 0; i < count; ++i)
    {
      entry_t const* const e = nth(i);
      if (e->number < a || e->number > b) continue;
      if (shown == HISTORY_MOST)
      {
        ++skipped;
        continue;
      }
      show(e, today);
      ++shown;
    }
    if (!shown)
      print(vaf("^3history: nothing in that range; entries %i to %i are kept\n", nth(0)->number, newest(0)->number));
    else if (skipped)
      print(vaf("^3history: %i more up to %i not shown (%i lines at a time)\n", skipped, b, HISTORY_MOST));
    return;
  }

  // a count, or a text with an optional count
  char const* text = NULL;
  long        want = HISTORY_DEFAULT;
  if (argc > 1)
  {
    if (is_number(arg))
      want = strtol(arg, NULL, 10);
    else
    {
      text = arg;
      if (argc > 2)
      {
        char n[32];
        trap_Argv(2, n, sizeof(n));
        if (is_number(n)) want = strtol(n, NULL, 10);
      }
    }
  }
  if (want <= 0) want = HISTORY_DEFAULT;
  if (want > HISTORY_MOST) want = HISTORY_MOST;

  // the newest `want` that qualify, shown oldest first
  static int32_t picked[HISTORY_MOST];
  int32_t        n = 0;
  for (int32_t i = count - 1; i >= 0 && n < want; --i)
    if (!text || contains(nth(i)->text, text)) picked[n++] = i;
  if (!n)
  {
    print(vaf("^3history: no entry contains ^7%s\n", text ? text : ""));
    return;
  }
  for (int32_t i = n - 1; i >= 0; --i) show(nth(picked[i]), today);
}
