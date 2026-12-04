static Value vm_exec(VMState *s) {
  Act *frames = s->frames;
  Act *f = &frames[s->nframes - 1];
  Chunk *chunk = f->chunk;
  Instr *code = chunk->code;
  Value *consts = chunk->consts;
  Value *st = s->stack;
  int sp = s->sp;
  int ip = f->ip;
  int base = f->base;

  for (;;) {
    Instr in = code[ip++];
    switch (in.op) {
      case VOP_CONST: st[sp++] = consts[in.a]; break;
      case VOP_INT: st[sp++] = V_FROM_INT(in.a); break;
      case VOP_TRUE: st[sp++] = PYREL_TRUE; break;
      case VOP_FALSE: st[sp++] = PYREL_FALSE; break;
      case VOP_NONE: st[sp++] = PYREL_NONE; break;
      case VOP_LOADL: st[sp++] = st[base + in.a]; break;
      case VOP_STOREL: st[base + in.a] = st[--sp]; break;
      case VOP_LOADG: st[sp++] = rt_gcell_get(in.a); break;
      case VOP_STOREG: rt_gcell_set(in.a, st[--sp]); break;
      case VOP_ADD: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = V_FROM_INT((((int64_t)a) >> 2) + (((int64_t)b) >> 2));
        else st[sp++] = rt_add(a, b);
        break;
      }
      case VOP_SUB: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = V_FROM_INT((((int64_t)a) >> 2) - (((int64_t)b) >> 2));
        else st[sp++] = rt_sub(a, b);
        break;
      }
      case VOP_MUL: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = V_FROM_INT((((int64_t)a) >> 2) * (((int64_t)b) >> 2));
        else st[sp++] = rt_mul(a, b);
        break;
      }
      case VOP_LT: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = (((int64_t)a) >> 2) < (((int64_t)b) >> 2) ? PYREL_TRUE : PYREL_FALSE;
        else st[sp++] = rt_lt(a, b);
        break;
      }
      case VOP_LE: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = (((int64_t)a) >> 2) <= (((int64_t)b) >> 2) ? PYREL_TRUE : PYREL_FALSE;
        else st[sp++] = rt_le(a, b);
        break;
      }
      case VOP_GT: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = (((int64_t)a) >> 2) > (((int64_t)b) >> 2) ? PYREL_TRUE : PYREL_FALSE;
        else st[sp++] = rt_gt(a, b);
        break;
      }
      case VOP_GE: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = (((int64_t)a) >> 2) >= (((int64_t)b) >> 2) ? PYREL_TRUE : PYREL_FALSE;
        else st[sp++] = rt_ge(a, b);
        break;
      }
      case VOP_EQ: {
        Value b = st[--sp];
        Value a = st[--sp];
        if (a == b) st[sp++] = PYREL_TRUE;
        else if ((a & 3u) == 1u && (b & 3u) == 1u) st[sp++] = PYREL_FALSE;
        else st[sp++] = rt_eq(a, b);
        break;
      }
      case VOP_NE: {
        Value b = st[--sp];
        Value a = st[--sp];
        if (a == b) st[sp++] = PYREL_FALSE;
        else if ((a & 3u) == 1u && (b & 3u) == 1u) st[sp++] = PYREL_TRUE;
        else st[sp++] = rt_ne(a, b);
        break;
      }
      case VOP_NEG: {
        Value a = st[sp - 1];
        if ((a & 3u) == 1u) st[sp - 1] = V_FROM_INT(-(((int64_t)a) >> 2));
        else st[sp - 1] = rt_neg(a);
        break;
      }
      case VOP_NOT: {
        Value a = st[sp - 1];
        int t;
        if (a == PYREL_FALSE || a == PYREL_NONE) t = 0;
        else if ((a & 3u) == 1u) t = (((int64_t)a) >> 2) != 0;
        else t = rt_truthy(a);
        st[sp - 1] = t ? PYREL_FALSE : PYREL_TRUE;
        break;
      }
      case VOP_BITNOT: st[sp - 1] = rt_bitnot(st[sp - 1]); break;
      case VOP_DIV: {
        Value b = st[--sp];
        Value a = st[--sp];
        st[sp++] = rt_div(a, b);
        break;
      }
      case VOP_MOD: {
        Value b = st[--sp];
        Value a = st[--sp];
        st[sp++] = rt_mod(a, b);
        break;
      }
      case VOP_POW: {
        Value b = st[--sp];
        Value a = st[--sp];
        st[sp++] = rt_pow(a, b);
        break;
      }
      case VOP_FLOORDIV: {
        Value b = st[--sp];
        Value a = st[--sp];
        st[sp++] = rt_floordiv(a, b);
        break;
      }
      case VOP_IN: {
        Value b = st[--sp];
        Value a = st[--sp];
        st[sp++] = rt_contains(a, b);
        break;
      }
      case VOP_BITOR: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = V_FROM_INT((((int64_t)a) >> 2) | (((int64_t)b) >> 2));
        else st[sp++] = rt_bitor(a, b);
        break;
      }
      case VOP_BITXOR: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = V_FROM_INT((((int64_t)a) >> 2) ^ (((int64_t)b) >> 2));
        else st[sp++] = rt_bitxor(a, b);
        break;
      }
      case VOP_BITAND: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = V_FROM_INT((((int64_t)a) >> 2) & (((int64_t)b) >> 2));
        else st[sp++] = rt_bitand(a, b);
        break;
      }
      case VOP_SHL: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = V_FROM_INT((((int64_t)a) >> 2) << (((int64_t)b) >> 2));
        else st[sp++] = rt_shl(a, b);
        break;
      }
      case VOP_SHR: {
        Value b = st[--sp];
        Value a = st[--sp];
        if ((a & 3u) == 1u && (b & 3u) == 1u)
          st[sp++] = V_FROM_INT((((int64_t)a) >> 2) >> (((int64_t)b) >> 2));
        else st[sp++] = rt_shr(a, b);
        break;
      }
      case VOP_JMP: ip = in.a; break;
      case VOP_JF: {
        Value v = st[--sp];
        int t;
        if (v == PYREL_FALSE || v == PYREL_NONE) t = 0;
        else if ((v & 3u) == 1u) t = (((int64_t)v) >> 2) != 0;
        else t = rt_truthy(v);
        if (!t) ip = in.a;
        break;
      }
      case VOP_JT: {
        Value v = st[--sp];
        int t;
        if (v == PYREL_FALSE || v == PYREL_NONE) t = 0;
        else if ((v & 3u) == 1u) t = (((int64_t)v) >> 2) != 0;
        else t = rt_truthy(v);
        if (t) ip = in.a;
        break;
      }
      case VOP_POP: sp--; break;
      case VOP_DUP: st[sp] = st[sp - 1]; sp++; break;
      case VOP_CALL: {
        int argc = in.a;
        int fb = sp - 1 - argc;
        Value fn = st[fb];
        if (V_IS_OBJ(fn) && ((Obj *)(uintptr_t)fn)->type == OBJ_VMFUNC) {
          VMFuncObj *vf = (VMFuncObj *)(uintptr_t)fn;
          if (s->nframes >= VM_FRAME_LIMIT)
            rt_fatal("recursion limit exceeded (%d nested calls)", VM_FRAME_LIMIT);
          rt_enter_call();
          int nl = vf->nslots > 0 ? vf->nslots : 1;
          f->ip = ip;
          if (fb + nl + 16 > s->cap) stack_need(s, fb + nl + 16);
          st = s->stack;
          for (int i = 0; i < argc; i++) st[fb + i] = st[fb + 1 + i];
          for (int i = argc; i < nl; i++) st[fb + i] = PYREL_NONE;
          sp = fb + nl;
          Act *nf = frame_need(s);
          nf->chunk = (Chunk *)vf->chunk;
          nf->ip = 0;
          nf->base = fb;
          nf->nlocals = nl;
          nf->held = 1;
          frames = s->frames;
          f = &frames[s->nframes - 1];
          chunk = f->chunk;
          code = chunk->code;
          consts = chunk->consts;
          ip = 0;
          base = fb;
          break;
        }
        Value r = rt_call(fn, st + sp - argc, argc);
        sp -= argc + 1;
        st = s->stack;
        st[sp++] = r;
        break;
      }
      case VOP_INDEX: {
        Value idx = st[--sp];
        Value basev = st[--sp];
        st[sp++] = rt_index(basev, idx);
        break;
      }
      case VOP_SETITEM: {
        Value v = st[--sp];
        Value idx = st[--sp];
        Value basev = st[--sp];
        rt_setitem(basev, idx, v);
        break;
      }
      case VOP_GETATTR: {
        Value basev = st[--sp];
        st[sp++] = rt_getattr(basev, const_cstr(consts[in.a]));
        break;
      }
      case VOP_SETATTR: {
        Value v = st[--sp];
        Value basev = st[--sp];
        rt_setattr(basev, const_cstr(consts[in.a]), v);
        break;
      }
      case VOP_LIST: {
        int n = in.a;
        Value r = rt_list(st + sp - n, n);
        sp -= n;
        st = s->stack;
        st[sp++] = r;
        break;
      }
      case VOP_DICT: {
        int n = in.a * 2;
        Value r = rt_dict_pairs(st + sp - n, in.a);
        sp -= n;
        st = s->stack;
        st[sp++] = r;
        break;
      }
      case VOP_SLICE: {
        Value end = st[--sp];
        Value start = st[--sp];
        Value basev = st[--sp];
        st[sp++] = rt_slice(basev, start, end);
        break;
      }
      case VOP_ITER: st[sp - 1] = rt_iter(st[sp - 1]); break;
      case VOP_NEXT: st[sp] = rt_iter_next(st[sp - 1]); sp++; break;
      case VOP_RETURN: {
        Value r = st[sp - 1];
        if (f->held) rt_leave_call();
        s->nframes--;
        s->sp = base;
        sp = base;
        if (s->nframes == 0) {
          s->sp = 0;
          return r;
        }
        frames = s->frames;
        f = &frames[s->nframes - 1];
        chunk = f->chunk;
        code = chunk->code;
        consts = chunk->consts;
        ip = f->ip;
        base = f->base;
        st = s->stack;
        st[sp++] = r;
        break;
      }
    }
    s->sp = sp;
    if (sp + 24 > s->cap) {
      stack_need(s, sp + 24);
      st = s->stack;
    }
  }
}

static Value vm_call(Value fn, Value *args, int n) {
  VMFuncObj *vf = (VMFuncObj *)(uintptr_t)fn;
  VMState s;
  memset(&s, 0, sizeof(s));
  int nl = vf->nslots > 0 ? vf->nslots : 1;
  stack_need(&s, nl + 32);
  for (int i = 0; i < nl; i++) s.stack[i] = i < n ? args[i] : PYREL_NONE;
  s.sp = nl;
  Act *f = frame_need(&s);
  f->chunk = (Chunk *)vf->chunk;
  f->ip = 0;
  f->base = 0;
  f->nlocals = nl;
  f->held = 0;
  rt_enter_call();
  Value r = vm_exec(&s);
  rt_leave_call();
  free(s.frames);
  free(s.stack);
  return r;
}

void vm_install(void) {
  g_vm_call = vm_call;
}

Value vm_program(Program *p) {
  vm_install();
  Chunk *main_chunk = new_chunk();
  compile_block(main_chunk, p->body);
  emit(main_chunk, VOP_NONE, 0);
  emit(main_chunk, VOP_RETURN, 0);
  VMState s;
  memset(&s, 0, sizeof(s));
  stack_need(&s, 64);
  s.stack[0] = PYREL_NONE;
  s.sp = 1;
  Act *f = frame_need(&s);
  f->chunk = main_chunk;
  f->ip = 0;
  f->base = 0;
  f->nlocals = 1;
  f->held = 0;
  Value result = vm_exec(&s);
  free(s.frames);
  free(s.stack);
  return result;
}
