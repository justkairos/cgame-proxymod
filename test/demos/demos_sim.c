/*
  getdemos / bestdemo and match.

  cg_demos.c and cg_grep.c are compiled into this file with a stand-in demos folder (a list of paths) and a
  stand-in engine. Checked: taking demo names apart, the four filters alone and mixed, fastest-per-runner, the
  switch from one line to a list, bestdemo's cvar and command, and what match turns its text into.

  Build (from the repository root, after a native cmake build so that version.h exists):
    gcc -O2 -fsanitize=address,undefined -Iinclude -I<build dir> test/demos/demos_sim.c src/cg_search.c \
        src/regex_lite.c src/q_shared.c src/q_math.c -lm -o demos_sim
*/
#include "../../src/cg_demos.c"
#undef MAX_PRINTED
#define usage      grep_usage
#define print_long grep_print_long
#include "../../src/cg_grep.c"
#undef usage

#include <stdarg.h>

// ---------------------------------------------------------------------------------------------- the folder

static char const* tree[] = {
  "run1[df.vq3]00.10.000(kairos.AMERICA).dm_68",
  "run1[mdf.vq3]00.09.500(kairos.AMERICA).dm_68",
  "run1[mdf.vq3]00.09.800(kairos.neptune).dm_68",
  "run1[mdf.vq3]00.08.000(w00dy.Germany)_12345.dm_68",
  "run1[df.cpm]00.07.000(kairos.AMERICA).dm_68",
  "run1[mdf.cpm]00.06.500(uN-DeaD!Enter.Russia).dm_68",
  "run1[mfc.vq3.1]00.03.000(kairos.AMERICA).dm_68",
  "run1[fs.vq3]some_trick(kairos.AMERICA).dm_68",
  "run1.short[df.vq3]00.05.000(kairos.AMERICA).dm_68",
  "run10[df.vq3]00.01.000(kairos.AMERICA).dm_68",
  "notes.txt",
  "._run1[mdf.vq3]00.01.000(w00dy.Germany).dm_68",
  "random_demo.dm_68",
  "tricks/run1[df.vq3]00.09.900(Kairos.AMERICA).dm_68",
  "tricks/run2[df.vq3]01.00.000(kairos.AMERICA).dm_68",
  "_not kairos/pack/run1[df.vq3]00.07.777(cyrus.USA).dm_68",
  "_not kairos/pack/run1[df.vq3]00.08.888(cyrus.USA).dm_68",
  "_not kairos/pack/[x]map[df.vq3]100.00.001([cl]an.guy.Nowhere).dm_67",
};

static char const** tree_list = tree;
static size_t       tree_num  = ARRAY_LEN(tree);

int sys_module_dir(char* out, size_t size)
{
  snprintf(out, size, "/q3/defrag");
  return 1;
}

int sys_list_dir(char const* path, sys_dir_cb cb, void* ctx)
{
  char const* const root = "/q3/defrag/demos";
  if (strncmp(path, root, strlen(root))) return 0;
  char const* dir = path + strlen(root);
  if (*dir == '/') ++dir;
  size_t const n = strlen(dir);
  static char  seen[256][128];
  size_t       num_seen = 0;
  for (size_t i = 0; i < tree_num; ++i)
  {
    char const* t = tree_list[i];
    if (n)
    {
      if (strncmp(t, dir, n) || t[n] != '/') continue;
      t += n + 1;
    }
    char const* const slash = strchr(t, '/');
    if (!slash)
    {
      cb(t, 0, ctx);
      continue;
    }
    char sub[128];
    snprintf(sub, sizeof(sub), "%.*s", (int)(slash - t), t);
    qboolean dup = qfalse;
    for (size_t k = 0; k < num_seen; ++k) dup |= !strcmp(seen[k], sub);
    if (dup || num_seen == ARRAY_LEN(seen)) continue;
    strcpy(seen[num_seen++], sub);
    cb(sub, 1, ctx);
  }
  return 1;
}

// ---------------------------------------------------------------------------------------------- the engine

static char          printed[65536];
static char          sent[2048];
static char          args[8][256];
static int32_t       num_args;
static char          cvar_bestdemo[256], cvar_runner[64], cvar_df_name[64] = "kairos";
static char const*   serverinfo = "\\sv_fps\\125\\mapname\\run1\\g_gametype\\0";
static playerState_t ps;

void trap_Print(char const* text)
{
  strncat(printed, text, sizeof(printed) - strlen(printed) - 1);
}
void trap_SendConsoleCommand(char const* text)
{
  snprintf(sent, sizeof(sent), "%s", text);
}
int32_t trap_Argc(void)
{
  return num_args;
}
void trap_Argv(int32_t n, char* buffer, int32_t len)
{
  snprintf(buffer, (size_t)len, "%s", n < num_args ? args[n] : "");
}
void trap_Cvar_Set(char const* name, char const* value)
{
  if (!strcmp(name, "mdd_bestdemo")) snprintf(cvar_bestdemo, sizeof(cvar_bestdemo), "%s", value);
}
void trap_Cvar_VariableStringBuffer(char const* name, char* buffer, int32_t size)
{
  char const* v = "";
  if (!strcmp(name, "mdd_demos_runner")) v = cvar_runner;
  if (!strcmp(name, "df_name")) v = cvar_df_name;
  if (!strcmp(name, "name")) v = "^1kai^4ros";
  snprintf(buffer, (size_t)size, "%s", v);
}
int32_t trap_FS_FOpenFile(char const* path, fileHandle_t* f, fsMode_t mode)
{
  (void)path;
  (void)mode;
  *f = 0;
  return -1;
}
void trap_FS_Read(void* buffer, int32_t len, fileHandle_t f)
{
  (void)buffer;
  (void)len;
  (void)f;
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
char const* CG_ConfigString(int32_t index)
{
  (void)index;
  return serverinfo;
}
playerState_t const* getPs(void)
{
  return &ps;
}
void init_cvars(cvarTable_t const* cvars, size_t size)
{
  (void)cvars;
  (void)size;
}

// the command a capture was asked for, and its answer
static char           captured_command[1024];
static capture_done_t captured_done;
void                  capture_command(char const* command, capture_done_t done)
{
  snprintf(captured_command, sizeof(captured_command), "%s", command);
  captured_done = done;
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

// runs a command line (words separated by |) and returns what it printed
static char const* run_cmd(void (*cmd)(void), char const* line)
{
  num_args = 0;
  char copy[1024];
  snprintf(copy, sizeof(copy), "%s", line);
  for (char* w = strtok(copy, "|"); w; w = strtok(NULL, "|")) snprintf(args[num_args++], sizeof(args[0]), "%s", w);
  printed[0] = 0;
  sent[0]    = 0;
  cmd();
  return printed;
}

static void expect(void (*cmd)(void), char const* line, char const* want)
{
  char const* const got = run_cmd(cmd, line);
  check(!strcmp(got, want), "%s\n   wanted: %s   got:    %s", line, want, got);
}

// demos_sim <file with one path per line> <map> <command|arg|arg>...: the commands on a real folder's names
static int on_list(char const* file, char const* map, int num, char** cmds)
{
  FILE* const f = fopen(file, "rb");
  if (!f) return 2;
  static char* names[100000];
  static char  info[256];
  char         line[1024];
  size_t       n = 0;
  while (n < ARRAY_LEN(names) && fgets(line, sizeof(line), f))
  {
    char* s = line;
    if (!n && !strncmp(s, "\xef\xbb\xbf", 3)) s += 3;
    s[strcspn(s, "\r\n")] = 0;
    for (char* c = s; *c; ++c)
      if (*c == '\\') *c = '/';
    if (*s) names[n++] = strdup(s);
  }
  fclose(f);
  tree_list = (char const**)names;
  tree_num  = n;
  snprintf(info, sizeof(info), "\\mapname\\%s", map);
  serverinfo = info;
  scan_t s;
  scan(&s);
  printf("%i files, %i demos with a name that says what they are\n", (int)n, (int)s.num);
  free(s.list);
  for (int i = 0; i < num; ++i)
  {
    void (*cmd)(void) = !strncmp(cmds[i], "bestdemo", 8) ? cmd_bestdemo : cmd_getdemos;
    printf("> %s\n%s", cmds[i], run_cmd(cmd, cmds[i]));
    if (sent[0]) printf("(sent) %s", sent);
  }
  return 0;
}

int main(int argc, char** argv)
{
  if (argc > 2) return on_list(argv[1], argv[2], argc - 3, argv + 3);

  // ---- names
  demo_t d;
  check(
    parse_name("run1[mdf.vq3]00.09.500(kairos.AMERICA).dm_68", &d) && !strcmp(d.map, "run1") &&
      !strcmp(d.physics, "mdf.vq3") && !strcmp(d.player, "kairos") && d.time == 9500,
    "a plain name");
  check(
    parse_name("[x]map[df.vq3]100.00.001([cl]an.guy.Nowhere).dm_67", &d) && !strcmp(d.map, "[x]map") &&
      !strcmp(d.player, "[cl]an.guy") && d.time == 6000001,
    "brackets and dots in map and player (%s, %s, %i)",
    d.map,
    d.player,
    d.time);
  check(
    parse_name("a[mfc.cpm.2]01.02.003(p.c)_999.dm_68", &d) && !strcmp(d.physics, "mfc.cpm.2") && d.time == 62003,
    "a mode and a number behind");
  check(
    parse_name("a[mdf.vq3]00.08.880(yttoP.GERMANY)(0).dm_68", &d) && !strcmp(d.player, "yttoP") && d.time == 8880,
    "a (0) behind (%s)",
    d.player);
  check(
    parse_name("a[mdf.vq3]00.08.880((clan)bob.x)_5.DM_68", &d) && !strcmp(d.player, "(clan)bob"),
    "parentheses in a name (%s)",
    d.player);
  check(parse_name("z[fs.vq3]bellhopper(kairos.AMERICA).dm_68", &d) && d.time == -1, "a title has no time");
  check(
    !parse_name("random_demo.dm_68", &d) && !parse_name("notes.txt", &d) && !parse_name("a[kairos]b.dm_68", &d) &&
      !parse_name("a[df.vq3]00.01.000(p.c).zip", &d),
    "other files are no demos");

  // ---- getdemos: here and now, fastest of each runner (w00dy, kairos' 9.500, not his 9.800 or the offline 10.000,
  //      nor the folder's 9.900 under another spelling of the name; cyrus' faster one; the route demo is another map)
  expect(
    cmd_getdemos,
    "getdemos",
    "\"_not kairos/pack/run1[df.vq3]00.07.777(cyrus.USA).dm_68\" run1[mdf.vq3]00.08.000(w00dy.Germany)_12345.dm_68 "
    "run1[mdf.vq3]00.09.500(kairos.AMERICA).dm_68\n");
  expect(
    cmd_getdemos,
    "getdemos|runner=me|dir=.|all|list",
    "run1[mdf.vq3]00.09.500(kairos.AMERICA).dm_68\n"
    "run1[mdf.vq3]00.09.800(kairos.neptune).dm_68\nrun1[df.vq3]00.10.000(kairos.AMERICA).dm_68\n");
  expect(
    cmd_getdemos,
    "getdemos|physics=cpm",
    "run1[mdf.cpm]00.06.500(uN-DeaD!Enter.Russia).dm_68 run1[df.cpm]00.07.000(kairos.AMERICA).dm_68\n");
  expect(cmd_getdemos, "getdemos|p=vq3.1", "run1[mfc.vq3.1]00.03.000(kairos.AMERICA).dm_68\n");
  expect(cmd_getdemos, "getdemos|p=df.vq3|r=kairos|d=tricks", "tricks/run1[df.vq3]00.09.900(Kairos.AMERICA).dm_68\n");
  expect(cmd_getdemos, "getdemos|map=run2", "tricks/run2[df.vq3]01.00.000(kairos.AMERICA).dm_68\n");
  expect(
    cmd_getdemos,
    "getdemos|map=run*|runner=me|dir=.",
    "run1[mdf.vq3]00.09.500(kairos.AMERICA).dm_68 run1.short[df.vq3]00.05.000(kairos.AMERICA).dm_68 "
    "run10[df.vq3]00.01.000(kairos.AMERICA).dm_68\n");
  expect(
    cmd_getdemos,
    "getdemos|m=*|r=cy*|all|dir=_not kairos",
    "\"_not kairos/pack/run1[df.vq3]00.07.777(cyrus.USA).dm_68\" \"_not kairos/pack/run1[df.vq3]00.08.888(cyrus.USA).dm_68\"\n");
  expect(cmd_getdemos, "getdemos|dir=pack", "\"_not kairos/pack/run1[df.vq3]00.07.777(cyrus.USA).dm_68\"\n");
  expect(cmd_getdemos, "getdemos|p=fs.vq3|all", "run1[fs.vq3]some_trick(kairos.AMERICA).dm_68\n");
  expect(
    cmd_getdemos, "getdemos|p=fs.vq3", "getdemos: none of the 15 demos is map=run1 physics=fs.vq3 runner=* dir=*\n");
  check(
    strstr(run_cmd(cmd_getdemos, "getdemos|fast"), "know what to do with fast") && strstr(printed, "usage:"),
    "an unknown word");
  // every demo of every map is more than a line: a list
  run_cmd(cmd_getdemos, "getdemos|map=*|physics=*|all");
  int32_t lines = 0;
  for (char const* c = printed; *c; ++c) lines += *c == '\n';
  check(lines == 15 && !strchr(printed, '"'), "too long for a line: a list of 15 (%i)", lines);
  ps.pm_flags = PMF_PROMODE;
  expect(cmd_getdemos, "getdemos|runner=me", "run1[df.cpm]00.07.000(kairos.AMERICA).dm_68\n");

  // ---- bestdemo
  expect(cmd_bestdemo, "bestdemo", "run1[df.cpm]00.07.000(kairos.AMERICA).dm_68\n");
  check(!strcmp(cvar_bestdemo, "run1[df.cpm]00.07.000(kairos.AMERICA).dm_68"), "bestdemo: the cvar");
  ps.pm_flags = 0;
  expect(cmd_bestdemo, "bestdemo|demo_showline", "");
  check(
    !strcmp(sent, "demo_showline \"run1[mdf.vq3]00.09.500(kairos.AMERICA).dm_68\"\n"), "bestdemo <command>: %s", sent);
  strcpy(cvar_runner, "cyrus");
  expect(cmd_bestdemo, "bestdemo", "_not kairos/pack/run1[df.vq3]00.07.777(cyrus.USA).dm_68\n");
  strcpy(cvar_runner, "nobody");
  expect(cmd_bestdemo, "bestdemo|demo_showline", "bestdemo: no vq3 demo of nobody on run1\n");
  check(!sent[0] && !cvar_bestdemo[0], "bestdemo: nothing found, nothing run, the cvar empty");
  cvar_runner[0] = cvar_df_name[0] = 0;
  expect(cmd_bestdemo, "bestdemo", "run1[mdf.vq3]00.09.500(kairos.AMERICA).dm_68\n"); // the name without its colours

  // ---- match
  char* console[] = {
    "cg_drawTimer \"1\"", "Weapons: rocket launcher, plasma gun", "no such thing", "a*b and A.B (x)"
  };
  struct
  {
    char const* text;
    char const* want;
  } const m[] = {
    { "weapon", "Weapon\n^3match: 1 match in 1 of 4 lines\n" },
    { "*weapon*", "Weapons: rocket launcher, plasma gun\n^3match: 1 match in 1 of 4 lines\n" },
    { "cg_*timer", "cg_drawTimer\n^3match: 1 match in 1 of 4 lines\n" },
    { "a.b", "A.B\n^3match: 1 match in 1 of 4 lines\n" },
    { "a\\*b", "a*b\n^3match: 1 match in 1 of 4 lines\n" },
    { "(x)", "(x)\n^3match: 1 match in 1 of 4 lines\n" },
    { "nothing here", "^3match: 0 matches in 0 of 4 lines\n" },
  };
  for (size_t i = 0; i < ARRAY_LEN(m); ++i)
  {
    char line[256];
    snprintf(line, sizeof(line), "match|some command|%s", m[i].text);
    run_cmd(cmd_match, line);
    check(!strcmp(captured_command, "some command"), "match: runs the command");
    printed[0] = 0;
    captured_done(NULL, console, ARRAY_LEN(console));
    check(!strcmp(printed, m[i].want), "match \"%s\"\n   wanted: %s   got:    %s", m[i].text, m[i].want, printed);
  }
  check(strstr(run_cmd(cmd_match, "match|grep x"), "usage: match") != NULL, "match: usage");

  printf("%i checks, %i failed\n", checks, failed);
  return failed != 0;
}
