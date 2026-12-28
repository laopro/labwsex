#pragma once
#include <fnmatch.h>
#include <string.h>

static inline int own_icon_first(const char *name) {
  return !strcmp(name, "start-symbolic") || !strcmp(name, "object-select-symbolic") || !fnmatch("pan-*-symbolic", name, 0);
}
