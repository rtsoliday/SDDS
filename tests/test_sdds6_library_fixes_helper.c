/**
 * @file test_sdds6_library_fixes_helper.c
 * @brief Test driver for the SDDS 6.0.0 library fixes F-031 and F-034.
 *
 * @details
 * tests/test_sdds6_library_fixes.py compiles this program against the built SDDS
 * library and runs one subcommand per check.  Each subcommand prints plain
 * key=value lines that the pytest file asserts on.
 *
 * @section Usage
 * test_sdds6_library_fixes_helper <command> [arguments]
 *
 * @section Options
 * | Command | Description |
 * |---------|-------------|
 * | open-fail-fds file count | Open an unreadable file count times and report the lowest free descriptor before and after. |
 * | write-enum-binary file order | Write a binary enum page whose third code is unmapped (order: native, big or little). |
 * | read-enum file mode | Read the first page with auto-recovery on (mode: page, sparse or statistics). |
 * | last-rows file count | Read the last count values of the long column x on each page. |
 * | sparse-statistics-memory file count recover | Report heap growth of failed sparse-statistics reads. |
 * | write-array-pages file mode | Write two pages holding the long array aL (mode: ascii, binary or big). |
 * | setarray-reread file | Read a page, set an array on the input, then read the next page. |
 * | getparameter-unset-string file | Get an unset string parameter as a string. |
 * | error-stack count | Record count errors and print them all. |
 *
 * @copyright
 *   - (c) 2026 The University of Chicago, as Operator of Argonne National Laboratory.
 *
 * @license
 * This file is distributed under the terms of the Software License Agreement
 * found in the file LICENSE included with this distribution.
 *
 * @author SDDS maintainers
 */
#include "SDDS.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__APPLE__)
#  include <malloc/malloc.h>
#elif defined(__GLIBC__)
#  include <malloc.h>
#endif
#if !defined(_WIN32)
#  include <fcntl.h>
#  include <unistd.h>
#endif

/** @brief Print every queued SDDS error on one line and clear the stack. */
static void printErrorLine(void) {
  int32_t i, count = 0;
  char **messages = SDDS_GetErrorMessages(&count, SDDS_ALL_GetErrorMessages);
  printf("errors=");
  for (i = 0; i < count; i++) {
    char *s;
    for (s = messages[i]; *s; s++)
      putchar(*s == '\n' ? ' ' : *s);
    free(messages[i]);
  }
  putchar('\n');
  free(messages);
  SDDS_ClearErrors();
}

/** @brief Return the lowest free file descriptor, or -1 when unavailable. */
static int lowestFreeDescriptor(void) {
#if defined(_WIN32)
  return -1;
#else
  int fd = open("/dev/null", O_RDONLY);
  if (fd >= 0)
    close(fd);
  return fd;
#endif
}

/** @brief Return the bytes in use on the default heap, or -1 when unknown. */
static long long heapInUse(void) {
#if defined(__APPLE__)
  malloc_statistics_t stats;
  malloc_zone_statistics(NULL, &stats);
  return (long long)stats.size_in_use;
#elif defined(__GLIBC__) && (__GLIBC__ > 2 || (__GLIBC__ == 2 && __GLIBC_MINOR__ >= 33))
  struct mallinfo2 info = mallinfo2();
  return (long long)info.uordblks;
#else
  return -1;
#endif
}

/** @brief F-031: a rejected protocol version must not leave the stream open. */
static int openFailDescriptors(const char *file, int count) {
  int i, before, after;
  before = lowestFreeDescriptor();
  for (i = 0; i < count; i++) {
    SDDS_DATASET in;
    memset(&in, 0, sizeof(in));
    if (SDDS_InitializeInput(&in, (char *)file)) {
      printf("unexpected=open\n");
      return 1;
    }
    SDDS_ClearErrors();
  }
  after = lowestFreeDescriptor();
  printf("before=%d\nafter=%d\n", before, after);
  return 0;
}

/** @brief Write four rows (x double, s enum) and make the third code unmapped. */
static int writeEnumBinary(const char *file, const char *order) {
  SDDS_DATASET out;
  double x[4] = {1, 2, 3, 4};
  int32_t codes[4] = {0, 1, 0, 1}, bad = 7;
  unsigned char bytes[4];
  int i, big;
  FILE *fp;
  if (strcmp(order, "native"))
    setenv("SDDS_OUTPUT_ENDIANESS", order, 1);
  memset(&out, 0, sizeof(out));
  if (!SDDS_InitializeOutput(&out, SDDS_BINARY, 1, NULL, NULL, (char *)file) ||
      SDDS_DefineColumn(&out, "x", NULL, NULL, NULL, NULL, SDDS_DOUBLE, 0) < 0 ||
      SDDS_DefineEnumColumn(&out, "s", NULL, NULL, NULL, NULL, "0:A,1:B", 0) < 0 ||
      !SDDS_WriteLayout(&out) || !SDDS_StartPage(&out, 4) ||
      !SDDS_SetColumn(&out, SDDS_SET_BY_NAME, x, 4, "x") ||
      !SDDS_SetColumn(&out, SDDS_SET_BY_NAME, codes, 4, "s") ||
      !SDDS_WritePage(&out) || !SDDS_Terminate(&out)) {
    printErrorLine();
    return 1;
  }
  big = strcmp(order, "big") == 0 || (strcmp(order, "native") == 0 && SDDS_IsBigEndianMachine());
  for (i = 0; i < 4; i++)
    bytes[i] = (unsigned char)((uint32_t)bad >> (big ? 8 * (3 - i) : 8 * i));
  /* Rows are 12 bytes (x then s) and end the file; row 2's code starts 16 bytes before the end. */
  if (!(fp = fopen(file, "r+b")) || fseek(fp, -16, SEEK_END) || fwrite(bytes, 1, 4, fp) != 4 || fclose(fp)) {
    printf("patch=failed\n");
    return 1;
  }
  printf("written\n");
  return 0;
}

/** @brief F-031: invalid enum codes keep auto-recovery and report their row. */
static int readEnum(const char *file, const char *mode) {
  SDDS_DATASET in;
  int32_t result;
  memset(&in, 0, sizeof(in));
  if (!SDDS_InitializeInput(&in, (char *)file) || !SDDS_SetAutoReadRecovery(&in, SDDS_AUTOREADRECOVER)) {
    printErrorLine();
    return 1;
  }
  if (strcmp(mode, "sparse") == 0)
    result = SDDS_ReadPageSparse(&in, 0, 2, 1, 0);
  else if (strcmp(mode, "statistics") == 0)
    result = SDDS_ReadPageSparse(&in, 0, 2, 0, 1);
  else
    result = SDDS_ReadPage(&in);
  printf("result=%d\nautoRecover=%d\n", (int)result, (int)in.autoRecover);
  printErrorLine();
  SDDS_Terminate(&in);
  SDDS_ClearErrors();
  return 0;
}

/** @brief Print the selected rows of a long column for each input page. */
static int lastRows(const char *file, int count) {
  SDDS_DATASET in = {0};
  int32_t page;
  if (!SDDS_InitializeInput(&in, (char *)file)) {
    printErrorLine();
    return 1;
  }
  while ((page = SDDS_ReadPageLastRows(&in, count)) > 0) {
    int64_t row;
    printf("page%d=", (int)page);
    for (row = 0; row < in.n_rows; row++)
      printf("%s%d", row ? "," : "", (int)((int32_t *)in.data[0])[row]);
    putchar('\n');
  }
  if (!SDDS_Terminate(&in) || page != -1) {
    printErrorLine();
    return 1;
  }
  return 0;
}

/** @brief F-031: failed sparse-statistics reads must release their buffers. */
static int sparseStatisticsMemory(const char *file, int count, int recover) {
  int i;
  long long before = 0, after;
  for (i = 0; i <= count; i++) {
    SDDS_DATASET in;
    if (i == 1)
      before = heapInUse();
    memset(&in, 0, sizeof(in));
    if (!SDDS_InitializeInput(&in, (char *)file)) {
      printErrorLine();
      return 1;
    }
    if (recover && !SDDS_SetAutoReadRecovery(&in, SDDS_AUTOREADRECOVER))
      return 1;
    if (i == 0) {
      int32_t result = SDDS_ReadPageSparse(&in, 0, 1000, 0, 1);
      printf("result=%d\n", (int)result);
      printErrorLine();
    } else
      SDDS_ReadPageSparse(&in, 0, 1000, 0, 1);
    SDDS_Terminate(&in);
    SDDS_ClearErrors();
  }
  after = heapInUse();
  if (before < 0 || after < 0)
    printf("growth=unknown\n");
  else
    printf("growth=%lld\n", after - before);
  return 0;
}

/** @brief Write two pages that each hold the three-element long array aL. */
static int writeArrayPages(const char *file, const char *mode) {
  SDDS_DATASET out;
  int32_t values[2][3] = {{1, 2, 3}, {4, 5, 6}}, page;
  if (strcmp(mode, "big") == 0)
    setenv("SDDS_OUTPUT_ENDIANESS", "big", 1);
  memset(&out, 0, sizeof(out));
  if (!SDDS_InitializeOutput(&out, strcmp(mode, "ascii") ? SDDS_BINARY : SDDS_ASCII, 1, NULL, NULL, (char *)file) ||
      SDDS_DefineArray(&out, "aL", NULL, NULL, NULL, NULL, SDDS_LONG, 0, 1, NULL) < 0 ||
      SDDS_DefineColumn(&out, "x", NULL, NULL, NULL, NULL, SDDS_DOUBLE, 0) < 0 ||
      !SDDS_WriteLayout(&out)) {
    printErrorLine();
    return 1;
  }
  for (page = 0; page < 2; page++) {
    double x = page;
    if (!SDDS_StartPage(&out, 1) ||
        !SDDS_SetArrayVararg(&out, "aL", SDDS_POINTER_ARRAY | SDDS_CONTIGUOUS_DATA, values[page], 3) ||
        !SDDS_SetColumn(&out, SDDS_SET_BY_NAME, &x, 1, "x") || !SDDS_WritePage(&out)) {
      printErrorLine();
      return 1;
    }
  }
  if (!SDDS_Terminate(&out)) {
    printErrorLine();
    return 1;
  }
  printf("written\n");
  return 0;
}

/** @brief F-034: SDDS_SetArray on an input dataset followed by SDDS_ReadPage. */
static int setArrayReread(const char *file) {
  SDDS_DATASET in;
  int32_t replacement[3] = {7, 8, 9}, *data;
  fflush(stdout);
  memset(&in, 0, sizeof(in));
  if (!SDDS_InitializeInput(&in, (char *)file) || SDDS_ReadPage(&in) != 1 ||
      !SDDS_SetArrayVararg(&in, "aL", SDDS_POINTER_ARRAY | SDDS_CONTIGUOUS_DATA, replacement, 3) ||
      SDDS_ReadPage(&in) != 2) {
    printErrorLine();
    return 1;
  }
  data = in.array[0].data;
  printf("page2=%d,%d,%d\n", (int)data[0], (int)data[1], (int)data[2]);
  if (!SDDS_Terminate(&in)) {
    printErrorLine();
    return 1;
  }
  printf("terminated\n");
  return 0;
}

/** @brief F-034: an unset string parameter has no string and says so. */
static int getParameterUnsetString(const char *file) {
  SDDS_DATASET out;
  char *value;
  memset(&out, 0, sizeof(out));
  if (!SDDS_InitializeOutput(&out, SDDS_BINARY, 1, NULL, NULL, (char *)file) ||
      SDDS_DefineParameter(&out, "S", NULL, NULL, NULL, NULL, SDDS_STRING, NULL) < 0 ||
      !SDDS_WriteLayout(&out) || !SDDS_StartPage(&out, 1)) {
    printErrorLine();
    return 1;
  }
  value = SDDS_GetParameterAsString(&out, "S", NULL);
  printf("value=%s\n", value ? value : "<NULL>");
  free(value);
  printErrorLine();
  return 0;
}

/** @brief F-034: the error stack keeps a bounded number of recent messages. */
static int errorStack(int count) {
  int i;
  char message[64];
  for (i = 0; i < count; i++) {
    snprintf(message, sizeof(message), "message %d", i);
    SDDS_SetError(message);
  }
  printf("count=%d\n", (int)SDDS_NumberOfErrors());
  fflush(stdout);
  SDDS_PrintErrors(stdout, SDDS_VERBOSE_PrintErrors);
  printf("after=%d\n", (int)SDDS_NumberOfErrors());
  return 0;
}

int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IONBF, 0);
  if (argc == 4 && strcmp(argv[1], "open-fail-fds") == 0)
    return openFailDescriptors(argv[2], atoi(argv[3]));
  if (argc == 4 && strcmp(argv[1], "write-enum-binary") == 0)
    return writeEnumBinary(argv[2], argv[3]);
  if (argc == 4 && strcmp(argv[1], "read-enum") == 0)
    return readEnum(argv[2], argv[3]);
  if (argc == 4 && strcmp(argv[1], "last-rows") == 0)
    return lastRows(argv[2], atoi(argv[3]));
  if (argc == 5 && strcmp(argv[1], "sparse-statistics-memory") == 0)
    return sparseStatisticsMemory(argv[2], atoi(argv[3]), atoi(argv[4]));
  if (argc == 4 && strcmp(argv[1], "write-array-pages") == 0)
    return writeArrayPages(argv[2], argv[3]);
  if (argc == 3 && strcmp(argv[1], "setarray-reread") == 0)
    return setArrayReread(argv[2]);
  if (argc == 3 && strcmp(argv[1], "getparameter-unset-string") == 0)
    return getParameterUnsetString(argv[2]);
  if (argc == 3 && strcmp(argv[1], "error-stack") == 0)
    return errorStack(atoi(argv[2]));
  fprintf(stderr, "usage: %s <command> [arguments]\n", argv[0]);
  return 2;
}
