#ifndef PARSE_HELPERS_H
#define PARSE_HELPERS_H

#include <Arduino.h>

bool parseLong(const char *str, long *result);
bool parseFloat(const char *str, float *result);

#endif
