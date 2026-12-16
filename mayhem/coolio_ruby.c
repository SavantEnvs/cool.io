/*
 * coolio-ruby — a Ruby interpreter with the cool.io C extension linked in statically.
 *
 * Built by mayhem/build.sh with the project's normal flags so mayhem/test.sh can run upstream's
 * rspec suite against the extension compiled from this tree (the extension's code lives in this
 * executable instead of a dlopen'ed cool.io_ext.so). Behaves like `ruby`, with "cool.io_ext"
 * already loaded, so lib/cool.io.rb's `require "cool.io_ext"` resolves to it.
 */
#include <ruby.h>

void Init_cool(void);

int main(int argc, char **argv) {
  ruby_sysinit(&argc, &argv);
  {
    RUBY_INIT_STACK;
    ruby_init();
    void *node = ruby_options(argc, argv);
    Init_cool();
    rb_provide("cool.io_ext");
    rb_provide("cool.io_ext.so");
    return ruby_run_node(node);
  }
}
