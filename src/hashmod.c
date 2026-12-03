#include "hashmod.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t fnv1a(const char *s, size_t n) {
  uint64_t h = 1469598103934665603ULL;
  for (size_t i = 0; i < n; i++) {
    h ^= (unsigned char)s[i];
    h *= 1099511628211ULL;
  }
  return h;
}

static uint32_t crc32_bytes(const char *s, size_t n) {
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < n; i++) {
    crc ^= (unsigned char)s[i];
    for (int k = 0; k < 8; k++) {
      crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(crc & 1u));
    }
  }
  return ~crc;
}

static Value arg_text(Value v, size_t *n) {
  char *s = rt_to_cstr(v);
  *n = strlen(s);
  Value out = rt_string_make(s, *n);
  free(s);
  return out;
}

static Value bi_hash(int argc, Value *args) {
  if (argc != 1) rt_fatal("hash() takes one argument");
  size_t n = 0;
  Value text = arg_text(args[0], &n);
  StringObj *s = (StringObj *)(uintptr_t)text;
  uint64_t h = fnv1a(s->data, n);
  return V_FROM_INT((int64_t)h);
}

static Value bi_crc32(int argc, Value *args) {
  if (argc != 1) rt_fatal("crc32() takes one argument");
  size_t n = 0;
  Value text = arg_text(args[0], &n);
  StringObj *s = (StringObj *)(uintptr_t)text;
  uint32_t c = crc32_bytes(s->data, n);
  return V_FROM_INT((int64_t)c);
}

static Value bi_hex(int argc, Value *args) {
  if (argc != 1 || !V_IS_INT(args[0])) rt_fatal("hex() takes an integer");
  int64_t v = V_INT(args[0]);
  char buf[32];
  snprintf(buf, sizeof(buf), "0x%llx", (unsigned long long)v);
  return rt_string_lit(buf);
}

void hash_install(void) {
  rt_global_set("hash", rt_builtin("hash", bi_hash));
  rt_global_set("crc32", rt_builtin("crc32", bi_crc32));
  rt_global_set("hex", rt_builtin("hex", bi_hex));
}
