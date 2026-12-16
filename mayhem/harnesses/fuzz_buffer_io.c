/*
 * fuzz_buffer_io — drives Coolio::Buffer#read_from(io) / #write_to(io) (ext/cool.io/buffer.c), the
 * path Coolio::IO uses to move socket data, over real pipes.
 *
 * Per input: one fresh Coolio::Buffer and two fresh IO.pipe pairs. Byte 0 picks the node size: small
 *   (1..64) or, with its top bit set, larger than a page (4096..12224). Pipe B is shrunk to one page
 *   (F_SETPIPE_SZ) and non-blocking, so buffer_write_to sees short writes and EAGAIN: a node longer
 *   than the pipe's free space is only partly written and kept. Op stream after byte 0:
 *   (op, len, data[len]) records — write data into pipe A and call buf.read_from(A.r) (peer bytes
 *   arriving on a socket), interleaved with append / prepend / read(n) / read_frame / to_str, bulk
 *   append of len*64 filler bytes (so nodes can outgrow the pipe), and buf.write_to(B.w) either after
 *   draining B or with B pre-filled to leave only len*16 bytes free.
 * Ruby exceptions are the library's normal error path and are caught with rb_protect. All four pipe
 * ends are closed after every input, so no fd or buffer state survives between inputs.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1 /* F_SETPIPE_SZ */
#endif
#include <ruby.h>
#include <ruby/io.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <unistd.h>

#define PIPE_SZ 4096 /* pipe B capacity: one page */
#define BULK_CAP 16384 /* op 8 appends only below this buffer size */
static char filler[PIPE_SZ];

void Init_cool(void);

static VALUE cBuf;
static ID id_new, id_append, id_prepend, id_read, id_read_frame, id_to_str, id_read_from,
    id_write_to, id_pipe, id_close, id_fileno, id_size;
static const uint8_t *D;
static size_t N;
static VALUE pa, pb; /* [r, w] arrays for the current input */

static int fd_of(VALUE io) { return NUM2INT(rb_funcall(io, id_fileno, 0)); }

static void drain(int fd) {
  char tmp[4096];
  int fl = fcntl(fd, F_GETFL);
  fcntl(fd, F_SETFL, fl | O_NONBLOCK);
  while (read(fd, tmp, sizeof tmp) > 0) {
  }
}

static VALUE body(VALUE unused) {
  (void)unused;
  pa = rb_funcall(rb_cIO, id_pipe, 0);
  pb = rb_funcall(rb_cIO, id_pipe, 0);
  VALUE ar = rb_ary_entry(pa, 0), aw = rb_ary_entry(pa, 1);
  VALUE br = rb_ary_entry(pb, 0), bw = rb_ary_entry(pb, 1);
  int awfd = fd_of(aw), brfd = fd_of(br), bwfd = fd_of(bw);
  /* One-page pipe B, non-blocking: write(2) then fails with EAGAIN or returns short once it is full. */
  (void)fcntl(bwfd, F_SETPIPE_SZ, PIPE_SZ);
  fcntl(bwfd, F_SETFL, fcntl(bwfd, F_GETFL) | O_NONBLOCK);
  long ns = !N ? 8 : (D[0] & 0x80) ? 4096 + (long)(D[0] & 0x7f) * 64 : (D[0] % 64) + 1;
  volatile VALUE buf = rb_funcall(cBuf, id_new, 1, LONG2FIX(ns));
  size_t i = 1;
  while (i + 2 <= N) {
    uint8_t op = D[i] % 9;
    size_t raw = D[i + 1], len = raw; /* raw: for ops 3 and 8, which take no data bytes */
    i += 2;
    if (len > N - i) len = N - i;
    switch (op) {
    case 0:
    case 1: { /* peer data arrives: write it to the pipe, buffer reads it from the fd */
      ssize_t w = len ? write(awfd, D + i, len) : 0;
      (void)w;
      i += len;
      rb_funcall(buf, id_read_from, 1, ar);
      break;
    }
    case 2: rb_funcall(buf, id_write_to, 1, bw); drain(brfd); break;
    case 3: { /* pipe B left with only len*16 bytes free: the next node may be written in part */
      drain(brfd);
      size_t fill = PIPE_SZ - raw * 16;
      ssize_t w = write(bwfd, filler, fill);
      (void)w;
      rb_funcall(buf, id_write_to, 1, bw);
      break;
    }
    case 4: rb_funcall(buf, id_read, 1, INT2FIX((long)len + 1)); break;
    case 5: rb_funcall(buf, id_read_frame, 2, rb_str_new(0, 0), INT2FIX(len)); break;
    case 6: rb_funcall(buf, (len & 1) ? id_prepend : id_append, 1,
                       rb_str_new((const char *)D + i, (long)len));
      i += len;
      break;
    case 7: rb_funcall(buf, id_to_str, 0); break;
    case 8: { /* bulk append: len*64 copies of one byte, so a node can hold more than the pipe */
      /* Only for page-plus nodes (with 1..64-byte nodes it is thousands of node mallocs and write(2)s)
       * and while the buffer holds < BULK_CAP bytes (else every to_str/read copies hundreds of KiB);
       * either one drops the fuzzer from ~20k to ~1k exec/s. */
      if (ns <= PIPE_SZ || NUM2LONG(rb_funcall(buf, id_size, 0)) >= BULK_CAP) break;
      VALUE s = rb_str_new(0, (long)raw * 64);
      memset(RSTRING_PTR(s), (int)raw, raw * 64);
      rb_funcall(buf, id_append, 1, s);
      break;
    }
    }
  }
  rb_funcall(buf, id_write_to, 1, bw);
  drain(brfd);
  return Qnil;
}

static VALUE close_all(VALUE unused) {
  (void)unused;
  VALUE ps[2] = {pa, pb};
  for (int k = 0; k < 2; k++) {
    if (NIL_P(ps[k])) continue;
    for (int j = 0; j < 2; j++) {
      VALUE io = rb_ary_entry(ps[k], j);
      int st = 0;
      rb_protect((VALUE(*)(VALUE))rb_io_close, io, &st);
      if (st) rb_set_errinfo(Qnil);
    }
  }
  pa = pb = Qnil;
  return Qnil;
}

int LLVMFuzzerInitialize(int *argc, char ***argv) {
  (void)argc; (void)argv;
  ruby_init();
  Init_cool();
  cBuf = rb_path2class("Coolio::Buffer");
  rb_gc_register_address(&cBuf);
  pa = pb = Qnil;
  rb_gc_register_address(&pa);
  rb_gc_register_address(&pb);
  id_new = rb_intern("new");
  id_append = rb_intern("append");
  id_prepend = rb_intern("prepend");
  id_read = rb_intern("read");
  id_read_frame = rb_intern("read_frame");
  id_to_str = rb_intern("to_str");
  id_read_from = rb_intern("read_from");
  id_write_to = rb_intern("write_to");
  id_pipe = rb_intern("pipe");
  id_close = rb_intern("close");
  id_fileno = rb_intern("fileno");
  id_size = rb_intern("size");
  return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *d, size_t n) {
  int st = 0;
  D = d;
  N = n;
  rb_protect(body, Qnil, &st);
  if (st) rb_set_errinfo(Qnil);
  close_all(Qnil);
  return 0;
}
