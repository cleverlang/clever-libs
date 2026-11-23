
/* ---- clever-http: the layouts (src/abi.h, appended by tools/dist.sh) -----------------------
 * docs/DESIGN.md §1 describes every export; README.md has examples. */

/* results: a value below 2^63; INCOMPLETE; or an error, 2^64 - code (clever_http_error_code) */
#define CLEVER_HTTP_INCOMPLETE UINT64_MAX

/* clever_http_parse_*: info[] (16 words) */
enum {
  CLEVER_HTTP_I_METHOD = 0,       /* request: CLEVER_HTTP_M_* */
  CLEVER_HTTP_I_METHOD_OFF = 1, CLEVER_HTTP_I_METHOD_LEN = 2,
  CLEVER_HTTP_I_TARGET_OFF = 3, CLEVER_HTTP_I_TARGET_LEN = 4,   /* response: the reason-phrase */
  CLEVER_HTTP_I_MINOR = 5,        /* 0 or 1 */
  CLEVER_HTTP_I_FIELDS = 6,       /* field lines, 4 words each in hdrs[] */
  CLEVER_HTTP_I_FRAMING = 7,      /* CLEVER_HTTP_F_* */
  CLEVER_HTTP_I_CLEN = 8,         /* the Content-Length, with CLEVER_HTTP_F_LENGTH */
  CLEVER_HTTP_I_FLAGS = 9,        /* CLEVER_HTTP_FL_* */
  CLEVER_HTTP_I_HOST = 10,        /* request: the Host field line's index, or UINT64_MAX */
  CLEVER_HTTP_I_FORM = 11,        /* request: 0 origin, 1 absolute, 2 authority, 3 asterisk;
                                     response: the status code */
  CLEVER_HTTP_INFO_WORDS = 16
};
enum { CLEVER_HTTP_M_OTHER, CLEVER_HTTP_M_GET, CLEVER_HTTP_M_HEAD, CLEVER_HTTP_M_POST, CLEVER_HTTP_M_PUT,
       CLEVER_HTTP_M_DELETE, CLEVER_HTTP_M_CONNECT, CLEVER_HTTP_M_OPTIONS, CLEVER_HTTP_M_TRACE, CLEVER_HTTP_M_PATCH };
enum { CLEVER_HTTP_F_LENGTH = 0, CLEVER_HTTP_F_CHUNKED = 1, CLEVER_HTTP_F_UNTIL_CLOSE = 2, CLEVER_HTTP_F_NONE = 3 };
enum {
  CLEVER_HTTP_FL_KEEP_ALIVE = 1, CLEVER_HTTP_FL_CONN_CLOSE = 2, CLEVER_HTTP_FL_CONN_KEEP_ALIVE = 4,
  CLEVER_HTTP_FL_CONN_UPGRADE = 8, CLEVER_HTTP_FL_UPGRADE = 16, CLEVER_HTTP_FL_EXPECT_CONTINUE = 32,
  CLEVER_HTTP_FL_TE = 64, CLEVER_HTTP_FL_CL = 128
};

/* a field: 4 uint32_t (name offset, name length, value offset, value length); bit 31 of the
 * name length: HPACK never-indexed (set by clever_hpack_decode, honored by clever_hpack_encode) */
typedef struct { uint32_t name_off, name_len, value_off, value_len; } clever_http_field;
#define CLEVER_HTTP_NEVER_INDEX 0x80000000u

/* clever_http_chunked_*: the state (clever_http_chunked_size() words) */
enum { CLEVER_HTTP_CH_OUT = 2, CLEVER_HTTP_CH_DONE = 3, CLEVER_HTTP_CH_TOTAL = 6 };

/* clever_hpack_encode flags */
enum {
  CLEVER_HPACK_HUFFMAN_SHORTER = 0, CLEVER_HPACK_HUFFMAN_NEVER = 1, CLEVER_HPACK_HUFFMAN_ALWAYS = 2,
  CLEVER_HPACK_INDEX_LIKE_NGHTTP2 = 0, CLEVER_HPACK_INDEX_ALL = 4, CLEVER_HPACK_INDEX_NONE = 8
};
/* clever_hpack_decode flags */
enum { CLEVER_HPACK_VALIDATE = 1 };   /* RFC 9113 §8.2.1, §8.2.2 field checks */

enum {
  CLEVER_HTTP_E_INCOMPLETE = 1, CLEVER_HTTP_E_TOO_LARGE = 2, CLEVER_HTTP_E_CAPACITY = 3,
  CLEVER_HTTP_E_TOO_MANY_HEADERS = 4, CLEVER_HTTP_E_BAD_METHOD = 5, CLEVER_HTTP_E_BAD_TARGET = 6,
  CLEVER_HTTP_E_BAD_VERSION = 7, CLEVER_HTTP_E_BARE_LF = 8, CLEVER_HTTP_E_BARE_CR = 9,
  CLEVER_HTTP_E_BAD_HEADER_NAME = 10, CLEVER_HTTP_E_BAD_HEADER_VALUE = 11, CLEVER_HTTP_E_OBS_FOLD = 12,
  CLEVER_HTTP_E_BAD_CONTENT_LENGTH = 13, CLEVER_HTTP_E_CONFLICTING_CONTENT_LENGTH = 14,
  CLEVER_HTTP_E_CL_AND_TE = 15, CLEVER_HTTP_E_BAD_TRANSFER_ENCODING = 16,
  CLEVER_HTTP_E_CHUNKED_NOT_FINAL = 17, CLEVER_HTTP_E_TE_IN_HTTP10 = 18, CLEVER_HTTP_E_MISSING_HOST = 19,
  CLEVER_HTTP_E_DUPLICATE_HOST = 20, CLEVER_HTTP_E_BAD_HOST = 21, CLEVER_HTTP_E_BAD_STATUS = 22,
  CLEVER_HTTP_E_BODY_FORBIDDEN = 23, CLEVER_HTTP_E_BAD_CHUNK_SIZE = 30,
  CLEVER_HTTP_E_CHUNK_SIZE_OVERFLOW = 31, CLEVER_HTTP_E_BAD_CHUNK_EXT = 32,
  CLEVER_HTTP_E_BAD_CHUNK_END = 33, CLEVER_HTTP_E_BAD_TRAILER = 34, CLEVER_HPACK_E_BAD_INDEX = 40,
  CLEVER_HPACK_E_BAD_INTEGER = 41, CLEVER_HPACK_E_TRUNCATED = 42, CLEVER_HPACK_E_BAD_HUFFMAN = 43,
  CLEVER_HPACK_E_BAD_SIZE_UPDATE = 44, CLEVER_HPACK_E_CAPACITY = 45, CLEVER_HPACK_E_BAD_FIELD = 46,
  CLEVER_HPACK_E_BAD_CTX = 47
};
