/*
  ==============================
  getdemos [map=<m>] [runner=<r>] [physics=<p>] [dir=<d>] [all] [list|string]
  bestdemo [<command>]

  Both read the names of the demos in the mod's demos folder and every folder below it. Nothing is opened: what
  a demo is comes from the name defrag's autorecord gave it,

      <map>[<gametype>.<physics>[.<mode>]]<mm.ss.mmm>(<player>.<country>)[_<number>].dm_<protocol>

  A file that does not look like that is not listed. One that has a title where the time belongs (a freestyle
  demo) has no time and is listed only with `all`. A route behind the map (<map>.<route>[...]) is part of the
  map's name here: such a demo is found with map=<map>.<route> or map=<map>*, not as a run of <map>.

  getdemos without arguments: the fastest demo of every runner on the loaded map in the physics in use, fastest
  first, as one line of names separated by spaces - or one name per line if that line would be too long to put
  back into the console. bestdemo: the fastest of your own, also stored in the cvar mdd_bestdemo.

  The engine gives a cgame no directory listing that goes into subfolders, so the folder is read directly
  (sys_files.c). Names are relative to demos/, with forward slashes: what demo and demo_showline take.
  ==============================
*/
#include "cg_demos.h"

#include "cg_cvar.h"
#include "cg_local.h"
#include "cg_search.h"
#include "cg_utils.h"
#include "sys_files.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEMOS_DIR    "demos"
#define MAX_DEPTH    8    // folders below demos/
#define MAX_REL      240  // a demo's name with its folders
#define LINE_MAX_LEN 500  // longer than this is printed as a list (the engine's input line holds 512)
#define MAX_PRINTED  2000 // names printed by one command

static vmCvar_t demos_runner;

static cvarTable_t demos_cvars[] = {
  { &demos_runner, "mdd_demos_runner", "", CVAR_ARCHIVE_ND },
};

typedef struct
{
  char    rel[MAX_REL]; // folders and name below demos/
  char    map[64];
  char    physics[32]; // what is between the brackets: mdf.vq3, fc.cpm.2
  char    player[64];
  int32_t time; // ms; -1: none
} demo_t;

typedef struct
{
  demo_t*  list;
  size_t   num, cap;
  char     root[1024];   // .../demos
  char     dir[MAX_REL]; // the folder being read, below root; "" for root itself
  int32_t  depth;
  qboolean out_of_memory;
} scan_t;

// ---------------------------------------------------------------------------------------------- names

static qboolean is_digit(char c)
{
  return (qboolean)(c >= '0' && c <= '9');
}

// "12.34.567" (minutes may have any number of digits) to ms; -1 if `text` is anything else
static int32_t parse_time(char const* text, size_t len)
{
  size_t  i   = 0;
  int64_t min = 0;
  while (i < len && is_digit(text[i])) min = min * 10 + (text[i++] - '0');
  if (!i || i > 6) return -1;
  if (len - i != 7 || text[i] != '.' || !is_digit(text[i + 1]) || !is_digit(text[i + 2]) || text[i + 3] != '.')
    return -1;
  if (!is_digit(text[i + 4]) || !is_digit(text[i + 5]) || !is_digit(text[i + 6])) return -1;
  int32_t const sec = (text[i + 1] - '0') * 10 + (text[i + 2] - '0');
  int32_t const ms  = (text[i + 4] - '0') * 100 + (text[i + 5] - '0') * 10 + (text[i + 6] - '0');
  return (int32_t)(min * 60000 + sec * 1000 + ms);
}

// Is text[0..len) "<gametype>.<physics>" or "<gametype>.<physics>.<mode>" with vq3 or cpm as the physics?
static qboolean is_physics(char const* text, size_t len)
{
  char const* dot = memchr(text, '.', len);
  if (!dot || dot == text) return qfalse;
  size_t const left = len - (size_t)(dot + 1 - text);
  if (left < 3) return qfalse;
  if (Q_stricmpn(dot + 1, "vq3", 3) && Q_stricmpn(dot + 1, "cpm", 3)) return qfalse;
  return (qboolean)(left == 3 || dot[4] == '.');
}

static void copy_part(char* out, size_t size, char const* text, size_t len)
{
  if (len >= size) len = size - 1;
  memcpy(out, text, len);
  out[len] = 0;
}

// Takes a demo's file name apart. qfalse if it is not a demo or not named by the pattern at the top.
static qboolean parse_name(char const* name, demo_t* d)
{
  size_t len = strlen(name);
  // .dm_<digits>
  size_t ext = len;
  while (ext && is_digit(name[ext - 1])) --ext;
  if (ext == len || ext < 4 || Q_stricmpn(name + ext - 4, ".dm_", 4)) return qfalse;
  len = ext - 4;

  // the last [...] that holds a gametype and a physics
  size_t   open = 0, close = 0;
  qboolean found = qfalse;
  for (size_t i = 0; i < len; ++i)
  {
    if (name[i] != '[') continue;
    char const* const end = memchr(name + i + 1, ']', len - i - 1);
    if (!end) break;
    if (is_physics(name + i + 1, (size_t)(end - name) - i - 1))
    {
      open  = i;
      close = (size_t)(end - name);
      found = qtrue;
    }
  }
  if (!found || !open) return qfalse;

  // what a copy or a server hung on behind the name: _<number>, (<number>)
  for (;;)
  {
    size_t end = len;
    if (end && name[end - 1] == ')')
    {
      size_t i = end - 1;
      while (i && is_digit(name[i - 1])) --i;
      if (i && i < end - 1 && name[i - 1] == '(') end = i - 1;
    }
    else
    {
      while (end && is_digit(name[end - 1])) --end;
      if (end < len && end && name[end - 1] == '_')
        --end;
      else
        end = len;
    }
    if (end == len || end <= close + 1) break;
    len = end;
  }

  // (player.country): from the ( that ends the time - a name may have parentheses of its own - or, behind a
  // title, the last pair
  size_t rp = len;
  while (rp > close && name[rp - 1] != ')') --rp;
  if (rp <= close + 1) return qfalse;
  --rp; // at the )
  size_t            lp;
  char const* const first = memchr(name + close + 1, '(', rp - close - 1);
  if (first && parse_time(name + close + 1, (size_t)(first - name) - close - 1) >= 0)
  {
    lp = (size_t)(first - name);
  }
  else
  {
    lp = rp;
    while (lp > close && name[lp] != '(') --lp;
    if (lp <= close) return qfalse;
  }
  size_t dot = rp;
  while (dot > lp && name[dot] != '.') --dot;
  size_t const player_end = dot > lp ? dot : rp; // no country: all of it is the player
  if (player_end <= lp + 1) return qfalse;

  copy_part(d->map, sizeof(d->map), name, open);
  copy_part(d->physics, sizeof(d->physics), name + open + 1, close - open - 1);
  copy_part(d->player, sizeof(d->player), name + lp + 1, player_end - lp - 1);
  d->time = parse_time(name + close + 1, lp - close - 1);
  return qtrue;
}

// ---------------------------------------------------------------------------------------------- the folder

static void scan_dir(scan_t* s);

static void on_entry(char const* name, int is_dir, void* ctx)
{
  scan_t* const s = ctx;
  char          rel[MAX_REL];
  if ((size_t)snprintf(rel, sizeof(rel), "%s%s%s", s->dir, s->dir[0] ? "/" : "", name) >= sizeof(rel)) return;
  if (is_dir)
  {
    if (s->depth >= MAX_DEPTH) return;
    char keep[MAX_REL];
    memcpy(keep, s->dir, sizeof(keep));
    memcpy(s->dir, rel, sizeof(rel));
    ++s->depth;
    scan_dir(s);
    --s->depth;
    memcpy(s->dir, keep, sizeof(keep));
    return;
  }
  demo_t d;
  if (name[0] == '.' || !parse_name(name, &d)) return; // ._<name>: what a Mac leaves beside a copied file
  if (s->num == s->cap)
  {
    size_t const  cap  = s->cap ? s->cap * 2 : 1024;
    demo_t* const grow = realloc(s->list, cap * sizeof(demo_t));
    if (!grow)
    {
      s->out_of_memory = qtrue;
      return;
    }
    s->list = grow;
    s->cap  = cap;
  }
  memcpy(d.rel, rel, sizeof(rel));
  s->list[s->num++] = d;
}

static void scan_dir(scan_t* s)
{
  char path[1024 + MAX_REL + 2];
  snprintf(path, sizeof(path), "%s%s%s", s->root, s->dir[0] ? "/" : "", s->dir);
  sys_list_dir(path, on_entry, s);
}

// Every demo below the demos folder. qfalse if the folder can't be found.
static qboolean scan(scan_t* s)
{
  memset(s, 0, sizeof(*s));
  char mod[900];
  if (!sys_module_dir(mod, sizeof(mod))) return qfalse;
  snprintf(s->root, sizeof(s->root), "%s/%s", mod, DEMOS_DIR);
  return (qboolean)(sys_list_dir(s->root, on_entry, s) != 0);
}

// ---------------------------------------------------------------------------------------------- filters

typedef struct
{
  char     map[64], runner[64], physics[32], dir[MAX_REL]; // "": any
  qboolean all;                                            // every demo, not the fastest of each runner
} filter_t;

// The folder part of a demo's name; "" in demos/ itself.
static void folder_of(char const* rel, char* out, size_t size)
{
  char const* const slash = strrchr(rel, '/');
  copy_part(out, size, rel, slash ? (size_t)(slash - rel) : 0);
}

// physics as it is compared: the bracket's text, the same without the m of an online run, and without the
// gametype. "vq3" is then a run (df and mdf) in vq3 and nothing else; a fastcaps demo is "vq3.1" or "fc.vq3.1",
// a freestyle one only "fs.vq3".
static qboolean physics_matches(char const* pattern, char const* physics)
{
  if (glob_match(pattern, physics)) return qtrue;
  char const* p = physics;
  if ((p[0] == 'm' || p[0] == 'M') && p[1] && p[2] && p[3] == '.')
  {
    ++p;
    if (glob_match(pattern, p)) return qtrue;
  }
  // without the gametype, except for freestyle: a trick is no run
  if (!Q_stricmpn(p, "fs.", 3)) return qfalse;
  char const* const dot = strchr(p, '.');
  return (qboolean)(dot && glob_match(pattern, dot + 1));
}

// The same demo class for "fastest of each runner": online and offline runs are one.
static char const* physics_class(char const* physics)
{
  if ((physics[0] == 'm' || physics[0] == 'M') && physics[1] && physics[2] && physics[3] == '.') return physics + 1;
  return physics;
}

// dir=<d> is the folder <d> - its path below demos/ or just its name - and everything below it; "." is demos/
// itself and nothing below.
static qboolean dir_matches(char const* pattern, char const* rel)
{
  char folder[MAX_REL];
  folder_of(rel, folder, sizeof(folder));
  if (!strcmp(pattern, ".")) return (qboolean)!folder[0];
  if (!folder[0]) return qfalse;
  for (char* c = folder;; ++c)
  {
    if (*c && *c != '/') continue;
    char const keep = *c;
    *c              = 0;
    // the path down to this folder, or this folder's own name
    char const* const own = strrchr(folder, '/');
    qboolean const    ok  = glob_match(pattern, folder) || (own && glob_match(pattern, own + 1));
    *c                    = keep;
    if (ok) return qtrue;
    if (!keep) return qfalse;
  }
}

static qboolean passes(filter_t const* f, demo_t const* d)
{
  if (f->map[0] && !glob_match(f->map, d->map)) return qfalse;
  if (f->runner[0] && !glob_match(f->runner, d->player)) return qfalse;
  if (f->physics[0] && !physics_matches(f->physics, d->physics)) return qfalse;
  if (f->dir[0] && !dir_matches(f->dir, d->rel)) return qfalse;
  return (qboolean)(f->all || d->time >= 0);
}

static int by_runner(void const* a, void const* b)
{
  demo_t const* const x = a;
  demo_t const* const y = b;
  int                 r = Q_stricmp(x->map, y->map);
  if (!r) r = Q_stricmp(physics_class(x->physics), physics_class(y->physics));
  if (!r) r = Q_stricmp(x->player, y->player);
  if (!r) r = (x->time > y->time) - (x->time < y->time);
  return r ? r : Q_stricmp(x->rel, y->rel);
}

// by map, then fastest first; demos without a time behind those with one
static int by_time(void const* a, void const* b)
{
  demo_t const* const x = a;
  demo_t const* const y = b;
  int                 r = Q_stricmp(x->map, y->map);
  if (!r) r = (x->time < 0) - (y->time < 0);
  if (!r) r = (x->time > y->time) - (x->time < y->time);
  return r ? r : Q_stricmp(x->rel, y->rel);
}

// Leaves in s->list the demos the filter lets through, in the order they are printed. Returns how many.
static size_t select_demos(scan_t* s, filter_t const* f)
{
  size_t n = 0;
  for (size_t i = 0; i < s->num; ++i)
    if (passes(f, &s->list[i])) s->list[n++] = s->list[i];
  if (!f->all && n)
  {
    qsort(s->list, n, sizeof(demo_t), by_runner);
    size_t kept = 1;
    for (size_t i = 1; i < n; ++i)
    {
      demo_t const* const last = &s->list[kept - 1];
      demo_t const* const d    = &s->list[i];
      if (
        !Q_stricmp(last->map, d->map) && !Q_stricmp(physics_class(last->physics), physics_class(d->physics)) &&
        !Q_stricmp(last->player, d->player))
        continue; // a slower one of the same runner
      s->list[kept++] = *d;
    }
    n = kept;
  }
  if (n) qsort(s->list, n, sizeof(demo_t), by_time);
  s->num = n;
  return n;
}

// ---------------------------------------------------------------------------------------------- now

static void info_value(char const* info, char const* key, char* value, size_t size)
{
  value[0]             = 0;
  size_t const key_len = strlen(key);
  while (info && *info == '\\')
  {
    char const* const k   = info + 1;
    char const* const sep = strchr(k, '\\');
    if (!sep) return;
    char const* end = strchr(sep + 1, '\\');
    if (!end) end = sep + 1 + strlen(sep + 1);
    if ((size_t)(sep - k) == key_len && !Q_stricmpn(k, key, (int)key_len))
    {
      copy_part(value, size, sep + 1, (size_t)(end - sep - 1));
      return;
    }
    info = end;
  }
}

static void current_map(char* map, size_t size)
{
  info_value(CG_ConfigString(0 /* CS_SERVERINFO */), "mapname", map, size);
}

static char const* current_physics(void)
{
  return getPs()->pm_flags & PMF_PROMODE ? "cpm" : "vq3";
}

// Who "I" am in a demo's name: mdd_demos_runner, else defrag's df_name, else the player name without colours.
static void current_runner(char* runner, size_t size)
{
  trap_Cvar_VariableStringBuffer("mdd_demos_runner", runner, (int32_t)size);
  if (runner[0]) return;
  trap_Cvar_VariableStringBuffer("df_name", runner, (int32_t)size);
  if (runner[0]) return;
  char name[64];
  trap_Cvar_VariableStringBuffer("name", name, sizeof(name));
  size_t n = 0;
  for (char const* c = name; *c && n + 1 < size; ++c)
  {
    if (c[0] == '^' && c[1] && c[1] != '^')
    {
      ++c;
      continue;
    }
    runner[n++] = *c;
  }
  runner[n] = 0;
}

// ---------------------------------------------------------------------------------------------- getdemos

static void print_long(char const* text)
{
  for (size_t left = strlen(text); left;)
  {
    char         chunk[1001];
    size_t const n = left < sizeof(chunk) - 1 ? left : sizeof(chunk) - 1;
    memcpy(chunk, text, n);
    chunk[n] = 0;
    trap_Print(chunk);
    text += n;
    left -= n;
  }
}

static void usage(void)
{
  trap_Print("usage: getdemos [map=<m>] [runner=<r>] [physics=<p>] [dir=<d>] [all] [list|string]\n");
  trap_Print("  no arguments: the fastest demo of every runner on this map in the physics in use\n");
  trap_Print("  map=     a map name; left out: the loaded map; map=* every map\n");
  trap_Print("  runner=  a player name as the demo has it; runner=me is you (df_name or mdd_demos_runner)\n");
  trap_Print("  physics= vq3 or cpm (runs, online and offline), or what the demo has in brackets: mdf.vq3 fc.cpm.2;\n");
  trap_Print("           left out: the physics in use; physics=* any\n");
  trap_Print("  dir=     a folder below demos/ and what is in it; dir=. is demos/ itself only\n");
  trap_Print("  all      every demo that fits, not only each runner's fastest (also demos without a time)\n");
  trap_Print("  list     one name per line; string (the default): one line, unless it gets too long\n");
  trap_Print("  * in a value stands for any characters; without it the value has to be the whole name\n");
  trap_Print("  m= r= p= d= are short for the four; a value with a space goes in quotes whole: \"dir=old runs\"\n");
  trap_Print("  e.g. ^3getdemos runner=me all list^7    ^3getdemos map=* runner=me physics=cpm dir=tricks^7\n");
}

// "key=value": qtrue and the value if `arg` starts with one of the two spellings of the key.
static qboolean option(char const* arg, char const* key, char const* short_key, char* value, size_t size)
{
  char const* const keys[2] = { key, short_key };
  for (size_t i = 0; i < 2; ++i)
  {
    size_t const n = strlen(keys[i]);
    if (!Q_stricmpn(arg, keys[i], (int)n) && arg[n] == '=')
    {
      copy_part(value, size, arg + n + 1, strlen(arg + n + 1));
      return qtrue;
    }
  }
  return qfalse;
}

void cmd_getdemos(void)
{
  filter_t f;
  memset(&f, 0, sizeof(f));
  qboolean as_list = qfalse, map_given = qfalse, physics_given = qfalse;
  char     runner[64];
  current_runner(runner, sizeof(runner));

  int32_t const argc = trap_Argc();
  for (int32_t i = 1; i < argc; ++i)
  {
    char arg[MAX_STRING_CHARS];
    trap_Argv(i, arg, sizeof(arg));
    if (option(arg, "map", "m", f.map, sizeof(f.map)))
      map_given = qtrue;
    else if (option(arg, "physics", "p", f.physics, sizeof(f.physics)))
      physics_given = qtrue;
    else if (option(arg, "runner", "r", f.runner, sizeof(f.runner)))
    {
      if (!Q_stricmp(f.runner, "me")) copy_part(f.runner, sizeof(f.runner), runner, strlen(runner));
    }
    else if (option(arg, "dir", "d", f.dir, sizeof(f.dir)))
    {
      for (char* c = f.dir; *c; ++c)
        if (*c == '\\') *c = '/';
      size_t n = strlen(f.dir);
      while (n > 1 && f.dir[n - 1] == '/') f.dir[--n] = 0;
      if (!Q_stricmpn(f.dir, "demos/", 6)) memmove(f.dir, f.dir + 6, strlen(f.dir + 6) + 1);
    }
    else if (!Q_stricmp(arg, "all"))
      f.all = qtrue;
    else if (!Q_stricmp(arg, "list"))
      as_list = qtrue;
    else if (!Q_stricmp(arg, "string"))
      as_list = qfalse;
    else
    {
      if (Q_stricmp(arg, "?") && Q_stricmp(arg, "help"))
      {
        char line[MAX_STRING_CHARS + 64];
        snprintf(line, sizeof(line), "^1getdemos: don't know what to do with %s\n", arg);
        trap_Print(line);
      }
      usage();
      return;
    }
  }
  // left out, or given empty: here and now. A * is every one.
  if (!map_given || !f.map[0]) current_map(f.map, sizeof(f.map));
  if (!physics_given || !f.physics[0]) snprintf(f.physics, sizeof(f.physics), "%s", current_physics());
  if (!strcmp(f.map, "*")) f.map[0] = 0;
  if (!strcmp(f.physics, "*")) f.physics[0] = 0;
  if (!strcmp(f.runner, "*")) f.runner[0] = 0;
  if (!strcmp(f.dir, "*")) f.dir[0] = 0;

  scan_t s;
  if (!scan(&s))
  {
    trap_Print("^1getdemos: can't read the demos folder\n");
    return;
  }
  size_t const total = s.num;
  size_t const n     = select_demos(&s, &f);
  if (!n)
  {
    char line[512];
    snprintf(
      line,
      sizeof(line),
      "getdemos: none of the %i demos is map=%s physics=%s runner=%s dir=%s\n",
      (int32_t)total,
      f.map[0] ? f.map : "*",
      f.physics[0] ? f.physics : "*",
      f.runner[0] ? f.runner : "*",
      f.dir[0] ? f.dir : "*");
    trap_Print(line);
    free(s.list);
    return;
  }

  // one line if it fits into a console input line
  if (!as_list)
  {
    char   line[LINE_MAX_LEN + MAX_REL + 4];
    size_t len = 0;
    for (size_t i = 0; i < n && len <= LINE_MAX_LEN; ++i)
    {
      qboolean const quote = (qboolean)(strchr(s.list[i].rel, ' ') != NULL);
      len += (size_t)snprintf(
        line + len, sizeof(line) - len, "%s%s%s%s", i ? " " : "", quote ? "\"" : "", s.list[i].rel, quote ? "\"" : "");
    }
    if (len <= LINE_MAX_LEN)
    {
      line[len]     = '\n';
      line[len + 1] = 0;
      trap_Print(line);
      free(s.list);
      return;
    }
  }
  for (size_t i = 0; i < n && i < MAX_PRINTED; ++i)
  {
    char line[MAX_REL + 2];
    snprintf(line, sizeof(line), "%s\n", s.list[i].rel);
    print_long(line);
  }
  if (n > MAX_PRINTED)
  {
    char line[128];
    snprintf(line, sizeof(line), "^3getdemos: %i demos, the first %i shown\n", (int32_t)n, MAX_PRINTED);
    trap_Print(line);
  }
  free(s.list);
}

// ---------------------------------------------------------------------------------------------- bestdemo

void cmd_bestdemo(void)
{
  filter_t f;
  memset(&f, 0, sizeof(f));
  current_map(f.map, sizeof(f.map));
  snprintf(f.physics, sizeof(f.physics), "%s", current_physics());
  current_runner(f.runner, sizeof(f.runner));

  scan_t s;
  if (!scan(&s))
  {
    trap_Print("^1bestdemo: can't read the demos folder\n");
    return;
  }
  char           best[MAX_REL];
  qboolean const found = (qboolean)(select_demos(&s, &f) > 0);
  // a runner pattern (mdd_demos_runner kai*) can let several names through: the list is fastest first
  if (found) memcpy(best, s.list[0].rel, sizeof(best));
  free(s.list);

  trap_Cvar_Set("mdd_bestdemo", found ? best : "");
  if (!found)
  {
    char line[512];
    snprintf(line, sizeof(line), "bestdemo: no %s demo of %s on %s\n", f.physics, f.runner, f.map);
    trap_Print(line);
    return;
  }

  // bestdemo <command>: the command gets the demo as its last argument
  int32_t const argc = trap_Argc();
  if (argc > 1)
  {
    char   command[MAX_STRING_CHARS];
    size_t len = 0;
    for (int32_t i = 1; i < argc; ++i)
    {
      char arg[MAX_STRING_CHARS];
      trap_Argv(i, arg, sizeof(arg));
      qboolean const quote = (qboolean)(!arg[0] || strchr(arg, ' ') || strchr(arg, ';'));
      int const      w     = snprintf(command + len, sizeof(command) - len, quote ? "\"%s\" " : "%s ", arg);
      if (w < 0 || (size_t)w >= sizeof(command) - len - MAX_REL - 4)
      {
        trap_Print("^1bestdemo: command too long\n");
        return;
      }
      len += (size_t)w;
    }
    snprintf(command + len, sizeof(command) - len, "\"%s\"\n", best);
    trap_SendConsoleCommand(command);
    return;
  }
  char line[MAX_REL + 2];
  snprintf(line, sizeof(line), "%s\n", best);
  print_long(line);
}

void init_demos(void)
{
  init_cvars(demos_cvars, ARRAY_LEN(demos_cvars));
  trap_Cvar_Set("mdd_bestdemo", ""); // of the map before
}
