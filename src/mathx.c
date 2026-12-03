#include "mathx.h"

#include <math.h>

static double number(Value v) {
  if (V_IS_INT(v)) return (double)V_INT(v);
  if (V_IS_OBJ(v) && ((Obj *)(uintptr_t)v)->type == OBJ_FLOAT) {
    return ((FloatObj *)(uintptr_t)v)->d;
  }
  rt_fatal("expected a number");
  return 0;
}

static Value bi_gcd(int argc, Value *args) {
  if (argc != 2 || !V_IS_INT(args[0]) || !V_IS_INT(args[1])) {
    rt_fatal("gcd() takes two integers");
  }
  int64_t a = V_INT(args[0]);
  int64_t b = V_INT(args[1]);
  if (a < 0) a = -a;
  if (b < 0) b = -b;
  while (b) {
    int64_t t = a % b;
    a = b;
    b = t;
  }
  return V_FROM_INT(a);
}

static Value bi_lcm(int argc, Value *args) {
  if (argc != 2) rt_fatal("lcm() takes two integers");
  Value gv = bi_gcd(2, args);
  int64_t g = V_INT(gv);
  if (!g) return V_FROM_INT(0);
  int64_t a = V_INT(args[0]);
  int64_t b = V_INT(args[1]);
  return V_FROM_INT((a / g) * b);
}

static Value bi_clamp(int argc, Value *args) {
  if (argc != 3) rt_fatal("clamp() takes value, low and high");
  double v = number(args[0]);
  double lo = number(args[1]);
  double hi = number(args[2]);
  if (v < lo) v = lo;
  if (v > hi) v = hi;
  if (V_IS_INT(args[0]) && V_IS_INT(args[1]) && V_IS_INT(args[2])) {
    return V_FROM_INT((int64_t)v);
  }
  return rt_float(v);
}

static Value bi_lerp(int argc, Value *args) {
  if (argc != 3) rt_fatal("lerp() takes a, b and t");
  double a = number(args[0]);
  double b = number(args[1]);
  double t = number(args[2]);
  return rt_float(a + (b - a) * t);
}

static Value bi_degrees(int argc, Value *args) {
  if (argc != 1) rt_fatal("degrees() takes one argument");
  return rt_float(number(args[0]) * 180.0 / 3.141592653589793);
}

static Value bi_radians(int argc, Value *args) {
  if (argc != 1) rt_fatal("radians() takes one argument");
  return rt_float(number(args[0]) * 3.141592653589793 / 180.0);
}

static Value bi_hypot(int argc, Value *args) {
  if (argc != 2) rt_fatal("hypot() takes two arguments");
  return rt_float(hypot(number(args[0]), number(args[1])));
}

static Value bi_sign(int argc, Value *args) {
  if (argc != 1) rt_fatal("sign() takes one argument");
  double v = number(args[0]);
  if (v > 0) return V_FROM_INT(1);
  if (v < 0) return V_FROM_INT(-1);
  return V_FROM_INT(0);
}

void mathx_install(void) {
  rt_global_set("gcd", rt_builtin("gcd", bi_gcd));
  rt_global_set("lcm", rt_builtin("lcm", bi_lcm));
  rt_global_set("clamp", rt_builtin("clamp", bi_clamp));
  rt_global_set("lerp", rt_builtin("lerp", bi_lerp));
  rt_global_set("degrees", rt_builtin("degrees", bi_degrees));
  rt_global_set("radians", rt_builtin("radians", bi_radians));
  rt_global_set("hypot", rt_builtin("hypot", bi_hypot));
  rt_global_set("sign", rt_builtin("sign", bi_sign));
}
