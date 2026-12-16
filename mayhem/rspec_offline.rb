# Loaded by mayhem/test.sh with rspec --require. The image's build and the grader have no network,
# so skip the only two spec/dns_spec.rb examples that need it (they resolve and connect to real
# hostnames); the other DNS examples (hosts lookup, nameserver handling, response validation and
# parsing) run offline and stay in the oracle.
RSpec.configure do |c|
  c.filter_run_excluding full_description: /DNS (connects to valid domains|fires on_resolve_failed for invalid domains)\z/
end
