# liblzma

`src/` is the part of liblzma that raw LZMA1 encoding and decoding needs, copied unmodified from XZ Utils 5.2.5
(the copy bundled in the `lzma-sys` 0.1.20 crate). liblzma is in the public domain; see `COPYING`. 5.2.5 predates
the compromised 5.6.0 and 5.6.1 releases.

`config.h` is Wolper's: it enables only the LZMA1 encoder and decoder and the HC4 and BT4 match finders, single-threaded.

Match Ledger compresses its recordings with it (`MatchLedgerStreamFile.cpp`).
