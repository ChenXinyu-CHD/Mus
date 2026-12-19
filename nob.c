#include <threads.h>

#define NOB_IMPLEMENTATION
#include "3rd/nob.h"

#define WORK_DIR ".build/"
#define SRC_DIR  "example/"
#define TEST_DIR "tests/"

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

int test(void *arg) {
  int result = 0;
  String_Builder cmd_out = {0};
  String_Builder cmd_expect = {0};
  Cmd cmd = {0};

  String_Builder *path = arg;

  String_View choped = sb_to_sv(*path);
  if (!sv_chop_prefix(&choped, SVLIT(SRC_DIR)))
    UNREACHABLE("file must in "SRC_DIR);

  char *code   = temp_sprintf("../"SRC_DIR SV_Fmt, SV_Arg(choped));
  char *name   = temp_file_name(path->items);

  char *expect = temp_sprintf("../"TEST_DIR SV_Fmt".out", SV_Arg(choped));
  char *out    = temp_sprintf("../"WORK_DIR"%d.out", rand());

  cmd_append(&cmd, "../mcc", "-r", code);
  cmd_run(&cmd, .stdout_path = out, .stderr_path = out);

  if (!read_entire_file(out, &cmd_out))       return_defer(1);
  if (!read_entire_file(expect, &cmd_expect)) return_defer(1);

  if (sv_eq(sb_to_sv(cmd_out), sb_to_sv(cmd_expect))) {
    nob_log(NOB_INFO, SV_Fmt"...ok\n", SV_Arg(sb_to_sv(*path)));
    return_defer(0);
  } else {
    nob_log(NOB_ERROR, SV_Fmt"...err\n", SV_Arg(sb_to_sv(*path)));
    return_defer(1);
  }

  return_defer(0);
 defer:
  da_free(cmd_out);
  da_free(cmd_expect);
  da_free(cmd);
  if(file_exists(out)) delete_file(out);

  return result;
}

int update_test(void *arg) {
  int result = 0;
  Cmd cmd = {0};

  String_Builder *path = arg;

  String_View choped = sb_to_sv(*path);
  if (!sv_chop_prefix(&choped, SVLIT(SRC_DIR)))
    UNREACHABLE("file must in "SRC_DIR);

  char *code   = temp_sprintf("../"SRC_DIR SV_Fmt, SV_Arg(choped));
  char *name   = temp_file_name(path->items);
  char *out    = temp_sprintf("../"TEST_DIR SV_Fmt".out", SV_Arg(choped));

  cmd_append(&cmd, "../mcc", "-r", code);
  cmd_run(&cmd, .stdout_path = out, .stderr_path = out);

  return_defer(0);
 defer:
  da_free(cmd);

  return result;
}

void usage(FILE *stream, const char *name)
{
  fprintf(stream, "Usage: %s [test|update-test]", name);
}

int main(int argc, char **argv)
{
  NOB_GO_REBUILD_URSELF(argc, argv);

  char *self = nob_shift(argv, argc);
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

  char *cc = getenv("CC");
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

    Paths paths = { 0 };
    if (!walk_dir(SRC_DIR, collect_tests, .data = &paths)) return 1;

    if (!set_current_dir(WORK_DIR)) {
      nob_log(NOB_ERROR, "failed to cd "WORK_DIR);
      return 1;
    }

    size_t max_batch_size = nprocs();
    size_t i = 0;
    while (i < paths.count) {
      size_t batch_size = paths.count < max_batch_size ?
        paths.count : max_batch_size;
      thrd_t *threads = calloc(batch_size, sizeof(thrd_t));

      for (int t = 0; t < batch_size; ++t) {
        thrd_create(&threads[t], test_func, &paths.items[t]);
      }

      for (int t = 0; t < batch_size; ++t) {
        if (thrd_join(threads[t], NULL) != thrd_success) return 1;
      }

      free(threads);
      i += batch_size;
    }
  }

  return 0;
}

