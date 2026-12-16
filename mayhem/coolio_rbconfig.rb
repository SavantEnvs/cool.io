# Loaded by mayhem/test.sh into coolio-ruby: specs that spawn a child ruby (RbConfig.ruby) get
# coolio-ruby too, since the extension is linked into it rather than installed as cool.io_ext.so.
require 'rbconfig'
module RbConfig
  def self.ruby
    ENV.fetch('COOLIO_RUBY')
  end
end
