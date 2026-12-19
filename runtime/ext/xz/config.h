// liblzma as Wolper builds it: raw LZMA1 encoding and decoding only, single-threaded, little-endian x64.
#define HAVE_STDINT_H 1
#define HAVE_STDBOOL_H 1
#define HAVE_STRING_H 1
#define HAVE_INTTYPES_H 1

#define HAVE_ENCODER_LZMA1 1
#define HAVE_DECODER_LZMA1 1
#define HAVE_MF_HC4 1
#define HAVE_MF_BT4 1

#define SIZEOF_SIZE_T 8
#define TUKLIB_FAST_UNALIGNED_ACCESS 1
