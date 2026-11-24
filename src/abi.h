
/* ---- clever-tar: C ABI layouts and constants (src/abi.h, appended by tools/dist.sh) ---- */

/* Return value encoding:
 *   r < 0xFFFFFFFFFFFFFF01ULL  -> success value (0=EOF, 1=ENTRY, entry count, offset, etc.)
 *   r >= 0xFFFFFFFFFFFFFF01ULL -> error; code = (uint64_t)(0ULL - r) in [1..255]
 */
#define CLEVER_TAR_FAIL_MIN 0xFFFFFFFFFFFFFF01ULL
static inline int clever_tar_ok(uint64_t r) { return r < CLEVER_TAR_FAIL_MIN; }

/* Validation & compatibility flags */
enum {
  CLEVER_TAR_F_STRICT               = 0,
  CLEVER_TAR_F_ALLOW_SIGNED_CHKSUM  = 1,
  CLEVER_TAR_F_ALLOW_SINGLE_EOF     = 2,
  CLEVER_TAR_F_RELAX_PATHS          = 4,
  CLEVER_TAR_F_ALLOW_BACKSLASH      = 8,
  CLEVER_TAR_F_ALLOW_PAX_GNU_MIX    = 16
};

/* Archive format tags (entry[CLEVER_TAR_E_FORMAT]) */
enum {
  CLEVER_TAR_FMT_V7    = 0,
  CLEVER_TAR_FMT_USTAR = 1,
  CLEVER_TAR_FMT_GNU   = 2,
  CLEVER_TAR_FMT_PAX   = 3
};

/* Entry info word offsets (16 x uint64_t per entry) */
enum {
  CLEVER_TAR_E_FORMAT    = 0,
  CLEVER_TAR_E_TYPEFLAG  = 1,
  CLEVER_TAR_E_MODE      = 2,
  CLEVER_TAR_E_UID       = 3,
  CLEVER_TAR_E_GID       = 4,
  CLEVER_TAR_E_SIZE      = 5,
  CLEVER_TAR_E_MTIME     = 6,
  CLEVER_TAR_E_DEVMAJOR  = 7,
  CLEVER_TAR_E_DEVMINOR  = 8,
  CLEVER_TAR_E_DATA_OFF  = 9,
  CLEVER_TAR_E_PATH_OFF  = 10,
  CLEVER_TAR_E_PATH_LEN  = 11,
  CLEVER_TAR_E_LINK_OFF  = 12,
  CLEVER_TAR_E_LINK_LEN  = 13,
  CLEVER_TAR_E_HDR_OFF   = 14,
  CLEVER_TAR_E_FLAGS     = 15,
  CLEVER_TAR_ENTRY_WORDS = 16
};

/* Entry flag bits (entry[CLEVER_TAR_E_FLAGS]) */
enum {
  CLEVER_TAR_EF_PATH_IN_SCRATCH = 1,
  CLEVER_TAR_EF_LINK_IN_SCRATCH = 2,
  CLEVER_TAR_EF_HAS_PAX_X       = 4,
  CLEVER_TAR_EF_HAS_PAX_G       = 8,
  CLEVER_TAR_EF_HAS_GNU_L       = 16,
  CLEVER_TAR_EF_HAS_GNU_K       = 32,
  CLEVER_TAR_EF_SIGNED_CHKSUM   = 64
};

/* Reader state word count (24 x uint64_t) */
enum {
  CLEVER_TAR_ST_POS         = 0,
  CLEVER_TAR_ST_ENTRIES     = 1,
  CLEVER_TAR_ST_FLAGS       = 2,
  CLEVER_TAR_ST_EOF         = 3,
  CLEVER_TAR_STATE_WORDS    = 24
};

/* Scan stats word offsets (8 x uint64_t) */
enum {
  CLEVER_TAR_S_ENTRIES    = 0,
  CLEVER_TAR_S_FILES      = 1,
  CLEVER_TAR_S_DIRS       = 2,
  CLEVER_TAR_S_LINKS      = 3,
  CLEVER_TAR_S_DATA_BYTES = 4,
  CLEVER_TAR_S_PATH_BYTES = 5,
  CLEVER_TAR_S_DIGEST     = 6,
  CLEVER_TAR_S_CONSUMED   = 7,
  CLEVER_TAR_STATS_WORDS  = 8
};

/* Writer metadata word offsets (8 x uint64_t) */
enum {
  CLEVER_TAR_W_TYPEFLAG  = 0,
  CLEVER_TAR_W_MODE      = 1,
  CLEVER_TAR_W_UID       = 2,
  CLEVER_TAR_W_GID       = 3,
  CLEVER_TAR_W_MTIME     = 4,
  CLEVER_TAR_W_DEVMAJOR  = 5,
  CLEVER_TAR_W_DEVMINOR  = 6,
  CLEVER_TAR_W_RESERVED  = 7,
  CLEVER_TAR_WRITE_WORDS = 8
};

/* Error codes */
enum {
  CLEVER_TAR_ERR_NONE            = 0,
  CLEVER_TAR_ERR_CAPACITY        = 1,
  CLEVER_TAR_ERR_TRUNCATED       = 2,
  CLEVER_TAR_ERR_BAD_CHECKSUM    = 3,
  CLEVER_TAR_ERR_BAD_NUMBER      = 4,
  CLEVER_TAR_ERR_SIZE_OVERFLOW   = 5,
  CLEVER_TAR_ERR_BAD_PAX_FRAMING = 6,
  CLEVER_TAR_ERR_BAD_PAX_VALUE   = 7,
  CLEVER_TAR_ERR_PAX_CONFLICT    = 8,
  CLEVER_TAR_ERR_DANGLING_META   = 9,
  CLEVER_TAR_ERR_PATH_EMPTY      = 10,
  CLEVER_TAR_ERR_PATH_ABSOLUTE   = 11,
  CLEVER_TAR_ERR_PATH_TRAVERSAL  = 12,
  CLEVER_TAR_ERR_PATH_NUL        = 13,
  CLEVER_TAR_ERR_SYMLINK_ESCAPE  = 14,
  CLEVER_TAR_ERR_HARDLINK_ESCAPE = 15,
  CLEVER_TAR_ERR_NONZERO_SPECIAL = 16,
  CLEVER_TAR_ERR_BAD_EOF         = 17,
  CLEVER_TAR_ERR_BAD_TYPEFLAG    = 18,
  CLEVER_TAR_ERR_PATH_TOO_LONG   = 19
};
