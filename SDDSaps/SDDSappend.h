/**
 * @file SDDSappend.h
 * @brief Parameter comparisons shared by the SDDS append tools.
 * @license Software License Agreement in LICENSE.
 */
#ifndef SDDS_APPEND_H
#define SDDS_APPEND_H

#include "SDDS.h"
#include <stdlib.h>
#include <string.h>

/** @brief Compare parameters in their declared types without subtracting or narrowing. */
static int parameterValuesEqual(const void *a, const void *b, long type) {
  switch (type) {
  case SDDS_LONGDOUBLE:
    return *(const long double *)a == *(const long double *)b;
  case SDDS_DOUBLE:
    return *(const double *)a == *(const double *)b;
  case SDDS_FLOAT:
    return *(const float *)a == *(const float *)b;
  case SDDS_STRING:
    return strcmp(*(char *const *)a, *(char *const *)b) == 0;
  default:
    /* Integer, character and enum keys have a fixed-width representation. */
    return memcmp(a, b, SDDS_GetTypeSize(type)) == 0;
  }
}

/** @brief Check an incoming value before a fixed header can silently replace it. */
static int checkFixedParameter(SDDS_DATASET *destination, int32_t index, int32_t type, const void *value) {
  PARAMETER_DEFINITION *definition = destination->layout.parameter_definition + index;
  void *fixed;
  int equal;
  char message[256];

  if (!definition->fixed_value)
    return 1;
  if (!(fixed = SDDS_GetFixedValueParameter(destination, definition->name, NULL)))
    return 0;
  equal = definition->type == type && value && parameterValuesEqual(fixed, value, type);
  if (definition->type == SDDS_STRING)
    free(*(char **)fixed);
  free(fixed);
  if (!equal) {
    snprintf(message, sizeof(message), "Cannot append because fixed %sparameter %.120s has a different type or value",
             definition->type == SDDS_ENUM ? "enum " : "", definition->name);
    SDDS_SetError(message);
  }
  return equal;
}

#endif
