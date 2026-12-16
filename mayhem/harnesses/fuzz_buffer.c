/*
 * fuzz_buffer — drives Coolio::Buffer (ext/cool.io/buffer.c) through its public Ruby methods.
 *
 * The extension is linked in statically and initialised once with Init_cool() inside an embedded
 * Ruby VM. Each input is an op stream:
 *   byte 0            -> node size for Coolio::Buffer.new (1..64, small sizes force multi-node paths)
 *   then (op, len, data[len]) records calling append / prepend / << / read(n) / read / read_frame /
 *   to_str / clear / size / empty?, including read_frame with non-String or frozen first arguments
 *   (the input validation fixed by upstream 9b7e768e23) and read/to_str (6d1053fb9a).
 * Ruby exceptions (ArgumentError, TypeError, FrozenError …) are the library's normal error path and
 * are caught with rb_protect; a fresh Buffer is created per input, and no process-global setting
 * (Buffer.default_node_size=) is ever changed, so each input's result depends only on that input.
 */
#include <ruby.h>
#include <stdint.h>
#include <stddef.h>

void Init_cool(void);

static VALUE cBuf;
static ID id_new, id_append, id_prepend, id_shl, id_read, id_read_frame, id_to_str, id_clear,
    id_size, id_empty, id_freeze;
static const uint8_t *D;
static size_t N;

static VALUE body(VALUE unused) {
  (void)unused;
  volatile VALUE buf = rb_funcall(cBuf, id_new, 1, INT2FIX(N ? (D[0] % 64) + 1 : 8));
  size_t i = 1;
  while (i + 2 <= N) {
    uint8_t op = D[i] % 12;
    size_t len = D[i + 1];
    i += 2;
    if (len > N - i) len = N - i;
    volatile VALUE s = rb_str_new((const char *)D + i, (long)len);
    switch (op) {
    case 0: rb_funcall(buf, id_append, 1, s); i += len; break;
    case 1: rb_funcall(buf, id_prepend, 1, s); i += len; break;
    case 2: rb_funcall(buf, id_shl, 1, s); i += len; break;
    case 3: rb_funcall(buf, id_read, 1, INT2FIX((long)len - 1)); break; /* includes 0/-1 */
    case 4: rb_funcall(buf, id_read, 0); break;
    case 5: { /* read_frame into a fresh String with a fuzzed mark byte */
      volatile VALUE o = rb_str_new(0, 0);
      VALUE r = rb_funcall(buf, id_read_frame, 2, o, INT2FIX(len));
      (void)r;
      break;
    }
    case 6: { /* read_frame into a String already holding data */
      volatile VALUE o = rb_str_new((const char *)D + i, (long)len);
      i += len;
      rb_funcall(buf, id_read_frame, 2, o, INT2FIX(len ? D[i - 1] : 0));
      break;
    }
    case 7: { /* read_frame with a non-String / frozen destination (upstream #97) */
      volatile VALUE o;
      switch (len % 4) {
      case 0: o = Qnil; break;
      case 1: o = INT2FIX(len); break;
      case 2: o = rb_funcall(rb_str_new("x", 1), id_freeze, 0); break;
      default: o = rb_ary_new(); break;
      }
      rb_funcall(buf, id_read_frame, 2, o, INT2FIX('\n'));
      break;
    }
    case 8: rb_funcall(buf, id_to_str, 0); break;
    case 9: rb_funcall(buf, id_clear, 0); break;
    case 10: rb_funcall(buf, id_size, 0); rb_funcall(buf, id_empty, 0); break;
    case 11: /* read_frame with an out-of-range or non-Integer mark */
      rb_funcall(buf, id_read_frame, 2, rb_str_new(0, 0),
                 (len & 1) ? INT2FIX(-(long)len - 1) : s);
      break;
    }
  }
  return Qnil;
}

int LLVMFuzzerInitialize(int *argc, char ***argv) {
  (void)argc; (void)argv;
  ruby_init();
  Init_cool();
  cBuf = rb_path2class("Coolio::Buffer");
  rb_gc_register_address(&cBuf);
  id_new = rb_intern("new");
  id_append = rb_intern("append");
  id_prepend = rb_intern("prepend");
  id_shl = rb_intern("<<");
  id_read = rb_intern("read");
  id_read_frame = rb_intern("read_frame");
  id_to_str = rb_intern("to_str");
  id_clear = rb_intern("clear");
  id_size = rb_intern("size");
  id_empty = rb_intern("empty?");
  id_freeze = rb_intern("freeze");
  return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *d, size_t n) {
  int st = 0;
  D = d;
  N = n;
  rb_protect(body, Qnil, &st);
  if (st) rb_set_errinfo(Qnil);
  return 0;
}
