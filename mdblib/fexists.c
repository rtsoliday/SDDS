/**
 * @file fexists.c
 * @brief Implementation of file existence checking function.
 *
 * @copyright 
 *   - (c) 2002 The University of Chicago, as Operator of Argonne National Laboratory.
 *   - (c) 2002 The Regents of the University of California, as Operator of Los Alamos National Laboratory.
 *
 * @license 
 * This file is distributed under the terms of the Software License Agreement
 * found in the file LICENSE included with this distribution.
 *
 * @author C. Saunders, R. Soliday
 */

#include "mdb.h"
#include <sys/stat.h>

/**
 * @brief Checks if a file exists.
 *
 * This function attempts to open the specified file in read mode. If the file is successfully opened,
 * it indicates that the file exists and the function returns 1. Otherwise, it returns 0.
 *
 * @param filename The name of the file to check for existence.
 * @return Returns 1 if the file exists, otherwise returns 0.
 */
long fexists(const char *filename) {
  FILE *fp;

  if ((fp = fopen(filename, FOPEN_READ_MODE))) {
    fclose(fp);
    return (1);
  }
  return (0);
}

/** @brief Compare file identities, including links and alternate path spellings. */
int sameExistingFile(const char *path1, const char *path2) {
#if defined(_WIN32)
  BY_HANDLE_FILE_INFORMATION info1, info2;
  HANDLE file1, file2;
  int same = 0;

  if (!path1 || !path2)
    return 0;
  if (_stricmp(path1, path2) == 0)
    return 1;
  file1 = CreateFileA(path1, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                      NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
  if (file1 == INVALID_HANDLE_VALUE)
    return 0;
  file2 = CreateFileA(path2, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                      NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
  if (file2 != INVALID_HANDLE_VALUE) {
    if (GetFileInformationByHandle(file1, &info1) &&
        GetFileInformationByHandle(file2, &info2)) {
      same = info1.dwVolumeSerialNumber == info2.dwVolumeSerialNumber &&
             info1.nFileIndexHigh == info2.nFileIndexHigh &&
             info1.nFileIndexLow == info2.nFileIndexLow;
    }
    CloseHandle(file2);
  }
  CloseHandle(file1);
  return same;
#else
  struct stat st1, st2;
  if (!path1 || !path2)
    return 0;
  if (strcmp(path1, path2) == 0)
    return 1;
  if (stat(path1, &st1) != 0 || stat(path2, &st2) != 0)
    return 0;
  return st1.st_dev == st2.st_dev && st1.st_ino == st2.st_ino;
#endif
}
