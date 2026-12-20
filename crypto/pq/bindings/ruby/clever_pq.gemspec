Gem::Specification.new do |s|
  s.name        = "clever_pq"
  s.version     = "0.2.0"
  s.summary     = "Formally verified, constant-time post-quantum cryptography (ML-KEM, ML-DSA, SLH-DSA)"
  s.description = "Native Ruby C extension for clever-pq covering FIPS 203 ML-KEM, FIPS 204 ML-DSA, " \
                  "FIPS 205 SLH-DSA (all 12 parameter sets), and the multi-threaded cached SLH-DSA Signer."
  s.authors     = ["clever-pq contributors"]
  s.homepage    = "https://github.com/cleverlang/clever-pq"
  s.license     = "Apache-2.0 WITH LLVM-exception"
  s.required_ruby_version = ">= 3.1"

  s.files       = Dir["lib/**/*.rb", "ext/**/*.{c,h,rb}", "README.md"]
  s.extensions  = ["ext/clever_pq/extconf.rb"]
end
