// Header-only C++20 wrapper for clever-pq (FIPS 203 ML-KEM, FIPS 204 ML-DSA, FIPS 205 SLH-DSA).
// Zero external dependencies; links against libclever_pq (include/clever_pq.h) (and optionally bindings/c/clever_pq_signer.c).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "clever_pq.h"
#ifndef CLEVER_PQ_NO_SIGNER
#include "clever_pq_signer.h"
#endif

namespace clever_pq {

namespace detail {
inline const uint8_t* ptr_or_dummy(std::span<const uint8_t> s) noexcept {
  static constexpr uint8_t dummy = 0;
  return s.empty() ? &dummy : s.data();
}
}  // namespace detail

// ============================ FIPS 203: ML-KEM ============================

namespace mlkem768 {
inline constexpr std::size_t EK_BYTES = 1184;
inline constexpr std::size_t DK_BYTES = 2400;
inline constexpr std::size_t CT_BYTES = 1088;
inline constexpr std::size_t SS_BYTES = 32;

struct KeyPair {
  std::array<uint8_t, EK_BYTES> ek;
  std::array<uint8_t, DK_BYTES> dk;
};

struct EncapsResult {
  std::array<uint8_t, CT_BYTES> ct;
  std::array<uint8_t, SS_BYTES> ss;
};

inline KeyPair keygen_internal(const std::array<uint8_t, 32>& d, const std::array<uint8_t, 32>& z) noexcept {
  KeyPair kp{};
  pq_mlkem768_keygen_internal(kp.ek.data(), kp.dk.data(), d.data(), z.data());
  return kp;
}

inline EncapsResult encaps_internal(const std::array<uint8_t, EK_BYTES>& ek, const std::array<uint8_t, 32>& m) noexcept {
  EncapsResult out{};
  pq_mlkem768_encaps_internal(out.ct.data(), out.ss.data(), ek.data(), m.data());
  return out;
}

inline std::array<uint8_t, SS_BYTES> decaps(const std::array<uint8_t, DK_BYTES>& dk,
                                            const std::array<uint8_t, CT_BYTES>& ct) noexcept {
  std::array<uint8_t, SS_BYTES> ss{};
  pq_mlkem768_decaps(ss.data(), dk.data(), ct.data());
  return ss;
}

inline bool check_ek(const std::array<uint8_t, EK_BYTES>& ek) noexcept { return pq_mlkem768_check_ek(ek.data()); }
inline bool check_dk(const std::array<uint8_t, DK_BYTES>& dk) noexcept { return pq_mlkem768_check_dk(dk.data()); }
}  // namespace mlkem768

namespace mlkem1024 {
inline constexpr std::size_t EK_BYTES = 1568;
inline constexpr std::size_t DK_BYTES = 3168;
inline constexpr std::size_t CT_BYTES = 1568;
inline constexpr std::size_t SS_BYTES = 32;

struct KeyPair {
  std::array<uint8_t, EK_BYTES> ek;
  std::array<uint8_t, DK_BYTES> dk;
};

struct EncapsResult {
  std::array<uint8_t, CT_BYTES> ct;
  std::array<uint8_t, SS_BYTES> ss;
};

inline KeyPair keygen_internal(const std::array<uint8_t, 32>& d, const std::array<uint8_t, 32>& z) noexcept {
  KeyPair kp{};
  pq_mlkem1024_keygen_internal(kp.ek.data(), kp.dk.data(), d.data(), z.data());
  return kp;
}

inline EncapsResult encaps_internal(const std::array<uint8_t, EK_BYTES>& ek, const std::array<uint8_t, 32>& m) noexcept {
  EncapsResult out{};
  pq_mlkem1024_encaps_internal(out.ct.data(), out.ss.data(), ek.data(), m.data());
  return out;
}

inline std::array<uint8_t, SS_BYTES> decaps(const std::array<uint8_t, DK_BYTES>& dk,
                                            const std::array<uint8_t, CT_BYTES>& ct) noexcept {
  std::array<uint8_t, SS_BYTES> ss{};
  pq_mlkem1024_decaps(ss.data(), dk.data(), ct.data());
  return ss;
}

inline bool check_ek(const std::array<uint8_t, EK_BYTES>& ek) noexcept { return pq_mlkem1024_check_ek(ek.data()); }
inline bool check_dk(const std::array<uint8_t, DK_BYTES>& dk) noexcept { return pq_mlkem1024_check_dk(dk.data()); }
}  // namespace mlkem1024

// ============================ FIPS 204: ML-DSA ============================

#define CLEVER_PQ_DEFINE_MLDSA(NS, CPREFIX, PK_N, SK_N, SIG_N)                                        \
  namespace NS {                                                                                       \
  inline constexpr std::size_t PK_BYTES = PK_N;                                                        \
  inline constexpr std::size_t SK_BYTES = SK_N;                                                        \
  inline constexpr std::size_t SIG_BYTES = SIG_N;                                                      \
  struct KeyPair {                                                                                     \
    std::array<uint8_t, PK_BYTES> pk;                                                                  \
    std::array<uint8_t, SK_BYTES> sk;                                                                  \
  };                                                                                                   \
  inline KeyPair keygen_internal(const std::array<uint8_t, 32>& xi) noexcept {                         \
    KeyPair kp{};                                                                                      \
    CPREFIX##_keygen_internal(kp.pk.data(), kp.sk.data(), xi.data());                                  \
    return kp;                                                                                         \
  }                                                                                                    \
  inline std::array<uint8_t, SIG_BYTES> sign(const std::array<uint8_t, SK_BYTES>& sk,                  \
                                             std::span<const uint8_t> msg,                             \
                                             std::span<const uint8_t> ctx = {},                        \
                                             const std::array<uint8_t, 32>& rnd = {}) {                \
    std::array<uint8_t, SIG_BYTES> sig{};                                                              \
    if (!CPREFIX##_sign(sig.data(), sk.data(), detail::ptr_or_dummy(msg), msg.size(),                  \
                        detail::ptr_or_dummy(ctx), ctx.size(), rnd.data())) {                          \
      throw std::invalid_argument(#NS ": sign failed (context > 255 bytes)");                          \
    }                                                                                                  \
    return sig;                                                                                        \
  }                                                                                                    \
  inline bool verify(const std::array<uint8_t, PK_BYTES>& pk, std::span<const uint8_t> msg,            \
                     const std::array<uint8_t, SIG_BYTES>& sig,                                        \
                     std::span<const uint8_t> ctx = {}) noexcept {                                     \
    return CPREFIX##_verify(pk.data(), detail::ptr_or_dummy(msg), msg.size(),                          \
                            detail::ptr_or_dummy(ctx), ctx.size(), sig.data());                        \
  }                                                                                                    \
  }

CLEVER_PQ_DEFINE_MLDSA(mldsa44, pq_mldsa44, 1312, 2560, 2420)
CLEVER_PQ_DEFINE_MLDSA(mldsa65, pq_mldsa65, 1952, 4032, 3309)
CLEVER_PQ_DEFINE_MLDSA(mldsa87, pq_mldsa87, 2592, 4896, 4627)
#undef CLEVER_PQ_DEFINE_MLDSA

// ============================ FIPS 205: SLH-DSA ============================

namespace slhdsa {

enum class SetId : uint8_t {
  Sha2_128s = 1,
  Sha2_128f = 2,
  Sha2_192s = 3,
  Sha2_192f = 4,
  Sha2_256s = 5,
  Sha2_256f = 6,
  Shake_128s = 7,
  Shake_128f = 8,
  Shake_192s = 9,
  Shake_192f = 10,
  Shake_256s = 11,
  Shake_256f = 12,
};

#define CLEVER_PQ_DEFINE_SLHDSA(NAME, ID, CPREFIX, N_VAL, SIG_VAL)                                         \
  struct NAME {                                                                                            \
    static constexpr SetId SET_ID = SetId::ID;                                                             \
    static constexpr std::size_t N = N_VAL;                                                                \
    static constexpr std::size_t PK_BYTES = 2 * N_VAL;                                                     \
    static constexpr std::size_t SK_BYTES = 4 * N_VAL;                                                     \
    static constexpr std::size_t SIG_BYTES = SIG_VAL;                                                      \
    struct KeyPair {                                                                                       \
      std::array<uint8_t, PK_BYTES> pk;                                                                    \
      std::array<uint8_t, SK_BYTES> sk;                                                                    \
    };                                                                                                     \
    static KeyPair keygen_internal(const std::array<uint8_t, N>& sk_seed,                                  \
                                   const std::array<uint8_t, N>& sk_prf,                                   \
                                   const std::array<uint8_t, N>& pk_seed) noexcept {                       \
      KeyPair kp{};                                                                                        \
      CPREFIX##_keygen_internal(kp.pk.data(), kp.sk.data(), sk_seed.data(), sk_prf.data(), pk_seed.data());\
      return kp;                                                                                           \
    }                                                                                                      \
    static std::vector<uint8_t> sign(const std::array<uint8_t, SK_BYTES>& sk,                              \
                                     std::span<const uint8_t> msg,                                         \
                                     std::span<const uint8_t> ctx = {},                                    \
                                     std::span<const uint8_t> addrnd = {}) {                               \
      const bool hedged = !addrnd.empty();                                                                 \
      if (hedged && addrnd.size() != N) throw std::invalid_argument(#NAME ": addrnd must be N bytes");     \
      std::array<uint8_t, N> zero{};                                                                       \
      std::vector<uint8_t> sig(SIG_BYTES);                                                                 \
      if (!CPREFIX##_sign_hardened(sig.data(), sk.data(), detail::ptr_or_dummy(msg), msg.size(),           \
                                   detail::ptr_or_dummy(ctx), ctx.size(),                                  \
                                   hedged ? addrnd.data() : zero.data(), hedged)) {                        \
        throw std::runtime_error(#NAME ": hardened sign failed (bad context or fault detected)");          \
      }                                                                                                    \
      return sig;                                                                                          \
    }                                                                                                      \
    static bool verify(const std::array<uint8_t, PK_BYTES>& pk, std::span<const uint8_t> msg,              \
                       std::span<const uint8_t> sig, std::span<const uint8_t> ctx = {}) noexcept {         \
      if (sig.size() != SIG_BYTES) return false;                                                           \
      return CPREFIX##_verify(pk.data(), detail::ptr_or_dummy(msg), msg.size(),                            \
                              detail::ptr_or_dummy(ctx), ctx.size(), sig.data());                          \
    }                                                                                                      \
  };

CLEVER_PQ_DEFINE_SLHDSA(Sha2_128s, Sha2_128s, pq_slhdsa_sha2_128s, 16, 7856)
CLEVER_PQ_DEFINE_SLHDSA(Sha2_128f, Sha2_128f, pq_slhdsa_sha2_128f, 16, 17088)
CLEVER_PQ_DEFINE_SLHDSA(Sha2_192s, Sha2_192s, pq_slhdsa_sha2_192s, 24, 16224)
CLEVER_PQ_DEFINE_SLHDSA(Sha2_192f, Sha2_192f, pq_slhdsa_sha2_192f, 24, 35664)
CLEVER_PQ_DEFINE_SLHDSA(Sha2_256s, Sha2_256s, pq_slhdsa_sha2_256s, 32, 29792)
CLEVER_PQ_DEFINE_SLHDSA(Sha2_256f, Sha2_256f, pq_slhdsa_sha2_256f, 32, 49856)
CLEVER_PQ_DEFINE_SLHDSA(Shake_128s, Shake_128s, pq_slhdsa_shake_128s, 16, 7856)
CLEVER_PQ_DEFINE_SLHDSA(Shake_128f, Shake_128f, pq_slhdsa_shake_128f, 16, 17088)
CLEVER_PQ_DEFINE_SLHDSA(Shake_192s, Shake_192s, pq_slhdsa_shake_192s, 24, 16224)
CLEVER_PQ_DEFINE_SLHDSA(Shake_192f, Shake_192f, pq_slhdsa_shake_192f, 24, 35664)
CLEVER_PQ_DEFINE_SLHDSA(Shake_256s, Shake_256s, pq_slhdsa_shake_256s, 32, 29792)
CLEVER_PQ_DEFINE_SLHDSA(Shake_256f, Shake_256f, pq_slhdsa_shake_256f, 32, 49856)
#undef CLEVER_PQ_DEFINE_SLHDSA

#ifndef CLEVER_PQ_NO_SIGNER
template <typename Scheme>
class Signer {
 public:
  Signer(const std::array<uint8_t, Scheme::SK_BYTES>& sk, unsigned threads = 1, unsigned cached_layers = 0) {
    ::Signer* raw = nullptr;
    int rc = clever_slhdsa_signer_new(&raw, static_cast<uint8_t>(Scheme::SET_ID), sk.data(), sk.size(),
                                      threads, cached_layers);
    if (rc != CLEVER_SLHDSA_OK || raw == nullptr) {
      throw std::runtime_error("clever_slhdsa_signer_new failed with code " + std::to_string(rc));
    }
    handle_.reset(raw);
  }

  std::vector<uint8_t> sign(std::span<const uint8_t> msg, std::span<const uint8_t> ctx = {},
                            std::span<const uint8_t> addrnd = {}) const {
    std::vector<uint8_t> sig(Scheme::SIG_BYTES);
    std::size_t written = 0;
    int rc = clever_slhdsa_signer_sign(handle_.get(), msg.empty() ? nullptr : msg.data(), msg.size(),
                                       ctx.empty() ? nullptr : ctx.data(), ctx.size(),
                                       addrnd.empty() ? nullptr : addrnd.data(), addrnd.size(),
                                       sig.data(), sig.size(), &written);
    if (rc != CLEVER_SLHDSA_OK || written != Scheme::SIG_BYTES) {
      throw std::runtime_error("clever_slhdsa_signer_sign failed with code " + std::to_string(rc));
    }
    return sig;
  }

 private:
  struct Deleter {
    void operator()(::Signer* s) const noexcept { clever_slhdsa_signer_free(s); }
  };
  std::unique_ptr<::Signer, Deleter> handle_;
};
#endif  // CLEVER_PQ_NO_SIGNER

}  // namespace slhdsa
}  // namespace clever_pq
