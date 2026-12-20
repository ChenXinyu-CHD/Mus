#include <threads.h>

#define NOB_IMPLEMENTATION
#include "3rd/nob.h"

#define WORK_DIR ".build/"
#define SRC_DIR  "example/"
#define TEST_DIR "tests/"

static const char *cc;

typedef struct {
  String_Builder *items;
  size_t count;
  size_t capacity;
} Paths;

bool collect_tests(Nob_Walk_Entry entry) {
  if (entry.type == FILE_DIRECTORY) return true;

  Paths *paths = entry.data;

  String_Builder sb = {0};
  sb_append_cstr(&sb, entry.path);
  da_append(paths, sb);

  return true;
}

const char *path_ref_to_src_dir(const char *filename)
{
  String_View sv = sv_from_cstr(filename);
  if (!sv_chop_prefix(&sv, SVLIT("../"SRC_DIR)))
    UNREACHABLE("file must in "SRC_DIR);
  return sv.data;
}

const char *temp_outfile(const char *filename, const char* prefix, const char *ext)
{
  const char *refpath = path_ref_to_src_dir(filename);
  const char *result  = temp_sprintf("../%s%s%s", prefix, refpath, ext);
  const char *dir     = temp_dir_name(result);
  if (!mkdir_if_not_exists(dir)) return NULL;

  return result;
}

bool build_run_test(const char *filename, const char *outfile)
{
  bool result = true;
  Cmd cmd = {0};

  char *name   = temp_file_name(filename);
  String_View name_sv = sv_from_cstr(name);
  if (sv_ends_with_cstr(name_sv, ".mus")) {
    cmd_append(&cmd, "../mcc", "-r", filename);
    cmd_run(&cmd, .stdout_path = outfile, .stderr_path = outfile);
  } else if (sv_ends_with_cstr(name_sv, ".c")) {
    const char *exec = temp_outfile(filename, WORK_DIR, ".exe");
    if (exec == NULL) return_defer(false);

    cmd_append(&cmd, cc, "-Wall", "-Wextra", "-fsanitize=undefined");
    cmd_append(&cmd, "-I../3rd", "-I../src");
    cmd_append(&cmd, "-o", exec, filename);
    if (!cmd_run(&cmd)) return_defer(false);

    cmd_append(&cmd, exec);
    cmd_run(&cmd, .stdout_path = outfile, .stderr_path = outfile);
  } else {
    return_defer(false);
  }
 defer:
  da_free(cmd);
  return result;
}

int test(void *arg) {
  int result = 0;
  String_Builder *path = arg;
  String_Builder sb_out = {0};
  String_Builder sb_expect = {0};

  const char *expect = temp_outfile(path->items, TEST_DIR, ".out");
  if (expect == NULL) return_defer(1);
  const char *out    = temp_outfile(path->items, WORK_DIR, ".out");
  if (out    == NULL) return_defer(1);
  if (!build_run_test(path->items, out)) return_defer(1);

  if (!read_entire_file(out,    &sb_out))    return_defer(1);
  if (!read_entire_file(expect, &sb_expect)) return_defer(1);

  if (sv_eq(sb_to_sv(sb_out), sb_to_sv(sb_expect))) {
    nob_log(NOB_INFO, SV_Fmt"...ok\n", SV_Arg(sb_to_sv(*path)));
    return_defer(0);
  } else {
    nob_log(NOB_ERROR, SV_Fmt"...err\n", SV_Arg(sb_to_sv(*path)));
    return_defer(1);
  }

  return_defer(0);
 defer:
  da_free(sb_out);
  da_free(sb_expect);
  return result;
}

int update_test(void *arg) {
  int result = 0;
  Cmd cmd = {0};

  String_Builder *path = arg;

  const char *out = temp_outfile(path->items, TEST_DIR, ".out");
  if (!build_run_test(path->items, out)) return 1;

  return 0;
}

void usage(FILE *stream, const char *name)
{
  fprintf(stream, "Usage: %s [test|update-test]", name);
}

int main(int argc, char **argv)
{
  NOB_GO_REBUILD_URSELF(argc, argv);

  char *self = shift(argv, argc);
  thrd_start_t test_func = NULL;

  if (argc != 0) {
    char *command = shift(argv, argc);
    if (strcmp(command, "test") == 0) {
      test_func = test;
    } else if (strcmp(command, "update-test") == 0) {
      test_func = update_test;
    } else if (strcmp(command, "help")) {
      usage(stdout, self);
      return 0;
    } else {
      usage(stderr, self);
      return 1;
    }
  }

  if (argc != 0) {
    usage(stderr, self);
    return 1;
  }

  cc = getenv("CC");
  if (cc == NULL) cc = "cc";

  Cmd cmd = {0};
  cmd_append(&cmd, cc, "-Wall", "-Wextra");
  cmd_append(&cmd, "-O0", "-ggdb");
  cmd_append(&cmd, "-I./3rd");
  cmd_append(&cmd, "-o", "mcc", "src/mcc.c");
  if (!cmd_run(&cmd)) return 1;

  if (test_func != NULL) {
    if (!mkdir_if_not_exists(WORK_DIR)) {
      nob_log(NOB_ERROR, "failed to create "WORK_DIR" directory");
      return 1;
    }

    if (!set_current_dir(WORK_DIR)) {
      nob_log(NOB_ERROR, "failed to cd "WORK_DIR);
      return 1;
    }

    Paths paths = { 0 };
    if (!walk_dir("../"SRC_DIR, collect_tests, .data = &paths)) return 1;

    size_t max_batch_size = nprocs();
    if (max_batch_size == 0) max_batch_size = 1;
    size_t passed = 0;
    size_t i = 0;
    while (i < paths.count) {
      size_t remaining  = paths.count - i;
      size_t batch_size = remaining < max_batch_size ?
        remaining : max_batch_size;

      thrd_t *threads = calloc(batch_size, sizeof(thrd_t));
      if (threads == NULL) return 1;

      size_t created = 0;
      for (int t = 0; t < batch_size; ++t) {
        int r = thrd_create(&threads[created], test_func,
                            &paths.items[i + t]);
        if (r == thrd_success) created += 1;
      }

      for (size_t t = 0; t < created; ++t) {
        int r = 0;
        if (thrd_join(threads[t], &r) == thrd_success && r == 0) {
          passed += 1;
        }
      }

      free(threads);
      i += batch_size;
    }
    nob_log(NOB_INFO, "test passed %ld/%ld", passed, paths.count);
  }

  return 0;
}
