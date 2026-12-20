# frozen_string_literal: true

require "securerandom"
require "clever_pq/clever_pq_ext"

module CleverPQ
  module MLKEM768
    module_function

    def keygen
      Native.mlkem768_keygen(SecureRandom.random_bytes(32), SecureRandom.random_bytes(32))
    end

    def encaps(ek)
      Native.mlkem768_encaps(ek, SecureRandom.random_bytes(32))
    end

    def decaps(dk, ct)
      Native.mlkem768_decaps(dk, ct)
    end
  end

  module MLKEM1024
    module_function

    def keygen
      Native.mlkem1024_keygen(SecureRandom.random_bytes(32), SecureRandom.random_bytes(32))
    end

    def encaps(ek)
      Native.mlkem1024_encaps(ek, SecureRandom.random_bytes(32))
    end

    def decaps(dk, ct)
      Native.mlkem1024_decaps(dk, ct)
    end
  end

  module MLDSA44
    module_function
    def keygen; Native.mldsa44_keygen(SecureRandom.random_bytes(32)); end
    def sign(sk, msg, ctx: "", deterministic: false)
      rnd = deterministic ? ("\x00".b * 32) : SecureRandom.random_bytes(32)
      Native.mldsa44_sign(sk, msg, ctx, rnd)
    end
    def verify(pk, msg, sig, ctx: ""); Native.mldsa44_verify(pk, msg, ctx, sig); end
  end

  module MLDSA65
    module_function
    def keygen; Native.mldsa65_keygen(SecureRandom.random_bytes(32)); end
    def sign(sk, msg, ctx: "", deterministic: false)
      rnd = deterministic ? ("\x00".b * 32) : SecureRandom.random_bytes(32)
      Native.mldsa65_sign(sk, msg, ctx, rnd)
    end
    def verify(pk, msg, sig, ctx: ""); Native.mldsa65_verify(pk, msg, ctx, sig); end
  end

  module MLDSA87
    module_function
    def keygen; Native.mldsa87_keygen(SecureRandom.random_bytes(32)); end
    def sign(sk, msg, ctx: "", deterministic: false)
      rnd = deterministic ? ("\x00".b * 32) : SecureRandom.random_bytes(32)
      Native.mldsa87_sign(sk, msg, ctx, rnd)
    end
    def verify(pk, msg, sig, ctx: ""); Native.mldsa87_verify(pk, msg, ctx, sig); end
  end

  class SLHDSA
    SETS = {
      sha2_128s: [1, 16, 7856],
      sha2_128f: [2, 16, 17088],
      sha2_192s: [3, 24, 16224],
      sha2_192f: [4, 24, 35664],
      sha2_256s: [5, 32, 29792],
      sha2_256f: [6, 32, 49856],
      shake_128s: [7, 16, 7856],
      shake_128f: [8, 16, 17088],
      shake_192s: [9, 24, 16224],
      shake_192f: [10, 24, 35664],
      shake_256s: [11, 32, 29792],
      shake_256f: [12, 32, 49856]
    }.freeze

    attr_reader :name, :id, :n, :sig_bytes

    def initialize(name)
      key = name.to_sym
      entry = SETS[key] or raise ArgumentError, "unknown SLH-DSA set: #{name}"
      @name = key
      @id, @n, @sig_bytes = entry
    end

    def keygen
      Native.slh_keygen(@id, SecureRandom.random_bytes(@n), SecureRandom.random_bytes(@n), SecureRandom.random_bytes(@n))
    end

    def sign(sk, msg, ctx: "", deterministic: false)
      rnd = deterministic ? nil : SecureRandom.random_bytes(@n)
      Native.slh_sign(@id, sk, msg, ctx, rnd)
    end

    def verify(pk, msg, sig, ctx: "")
      Native.slh_verify(@id, pk, msg, ctx, sig)
    end

    def signer(sk, threads: 4, cached_layers: 1)
      SLHDSASigner.new(self, sk, threads: threads, cached_layers: cached_layers)
    end

    SETS.each_key do |k|
      const_set(k.to_s.upcase, new(k))
    end
  end

  class SLHDSASigner
    def initialize(set, sk, threads: 4, cached_layers: 1)
      @set = set.is_a?(SLHDSA) ? set : SLHDSA.new(set)
      @handle = SLHDSASignerHandle.new(@set.id, sk, threads, cached_layers)
    end

    def sign(msg, ctx: "", deterministic: false)
      rnd = deterministic ? nil : SecureRandom.random_bytes(@set.n)
      @handle.sign_raw(msg, ctx, rnd)
    end

    def close
      @handle.close
    end
  end
end
