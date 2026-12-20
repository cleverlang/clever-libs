#include "clever_pq.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>

int main() {
  // 1. ML-KEM-768 & ML-KEM-1024
  {
    std::array<uint8_t, 32> d{}, z{}, m{};
    for (size_t i = 0; i < 32; ++i) { d[i] = uint8_t(i + 1); z[i] = uint8_t(i + 33); m[i] = uint8_t(i + 65); }
    auto kp = clever_pq::mlkem768::keygen_internal(d, z);
    assert(clever_pq::mlkem768::check_ek(kp.ek));
    assert(clever_pq::mlkem768::check_dk(kp.dk));
    auto enc = clever_pq::mlkem768::encaps_internal(kp.ek, m);
    auto ss = clever_pq::mlkem768::decaps(kp.dk, enc.ct);
    assert(ss == enc.ss);

    auto kp2 = clever_pq::mlkem1024::keygen_internal(d, z);
    auto enc2 = clever_pq::mlkem1024::encaps_internal(kp2.ek, m);
    assert(clever_pq::mlkem1024::decaps(kp2.dk, enc2.ct) == enc2.ss);
  }

  // 2. ML-DSA-44, 65, 87
  {
    std::array<uint8_t, 32> xi{};
    for (size_t i = 0; i < 32; ++i) xi[i] = uint8_t(0xa0 + i);
    const uint8_t msg[] = "clever-pq C++20 ML-DSA test";
    auto kp = clever_pq::mldsa65::keygen_internal(xi);
    auto sig = clever_pq::mldsa65::sign(kp.sk, msg);
    assert(clever_pq::mldsa65::verify(kp.pk, msg, sig));
    sig[0] ^= 1;
    assert(!clever_pq::mldsa65::verify(kp.pk, msg, sig));
  }

  // 3. SLH-DSA one-shot + multi-threaded cached Signer
  {
    using S = clever_pq::slhdsa::Sha2_128f;
    std::array<uint8_t, S::N> s1{}, s2{}, s3{};
    for (size_t i = 0; i < S::N; ++i) { s1[i] = uint8_t(i + 1); s2[i] = uint8_t(i + 17); s3[i] = uint8_t(i + 33); }
    auto kp = S::keygen_internal(s1, s2, s3);
    const uint8_t msg[] = "clever-pq C++20 SLH-DSA test";
    auto sig1 = S::sign(kp.sk, msg);
    assert(S::verify(kp.pk, msg, sig1));

    clever_pq::slhdsa::Signer<S> signer(kp.sk, 4, 1);
    auto sig2 = signer.sign(msg);
    assert(sig1 == sig2);
    assert(S::verify(kp.pk, msg, sig2));

    sig2[0] ^= 0xff;
    assert(!S::verify(kp.pk, msg, sig2));
  }

  std::puts("C++20 bindings: PASS (ML-KEM-768/1024, ML-DSA-65, SLH-DSA-SHA2-128f + 4T cached Signer)");
  return 0;
}
