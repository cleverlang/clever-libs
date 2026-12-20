# frozen_string_literal: true

require "minitest/autorun"
require "clever_pq"

class TestCleverPQ < Minitest::Test
  def test_mlkem_roundtrip
    [CleverPQ::MLKEM768, CleverPQ::MLKEM1024].each do |kem|
      ek, dk = kem.keygen
      ct, ss1 = kem.encaps(ek)
      ss2 = kem.decaps(dk, ct)
      assert_equal ss1, ss2
    end
  end

  def test_mldsa_roundtrip_and_tamper
    msg = "clever-pq ruby ml-dsa test"
    ctx = "rb-ctx"
    [CleverPQ::MLDSA44, CleverPQ::MLDSA65, CleverPQ::MLDSA87].each do |dsa|
      pk, sk = dsa.keygen
      sig = dsa.sign(sk, msg, ctx: ctx)
      assert dsa.verify(pk, msg, sig, ctx: ctx)
      bad = sig.dup
      bad.setbyte(0, bad.getbyte(0) ^ 1)
      refute dsa.verify(pk, msg, bad, ctx: ctx)
    end
  end

  def test_slhdsa_and_cached_signer
    msg = "clever-pq ruby slh-dsa test"
    ctx = "rb-slh"
    [CleverPQ::SLHDSA::SHA2_128F, CleverPQ::SLHDSA::SHAKE_128F, CleverPQ::SLHDSA::SHA2_128S].each do |slh|
      pk, sk = slh.keygen
      sig = slh.sign(sk, msg, ctx: ctx)
      assert slh.verify(pk, msg, sig, ctx: ctx)
      bad = sig.dup
      bad.setbyte(0, bad.getbyte(0) ^ 0x80)
      refute slh.verify(pk, msg, bad, ctx: ctx)
    end

    slh = CleverPQ::SLHDSA::SHA2_128F
    pk, sk = slh.keygen
    signer = slh.signer(sk, threads: 4, cached_layers: 1)
    begin
      sig = signer.sign(msg, ctx: ctx)
      assert slh.verify(pk, msg, sig, ctx: ctx)
    ensure
      signer.close
    end
  end
end
