#pragma once
#include <Arduino.h>

// Shared RFC 1951 reader for radar tiles and remote dashboards.
// The caller owns the tables. Each output defines its own history and yield policy.
namespace smalltv_deflate {
// LSB-first accumulator: Huffman codes arrive MSB-first in the stream.
template <class BitSrc> struct Reader {
  BitSrc*  s;
  uint32_t acc = 0;
  int      nbits = 0;

  bool ensure(int n) {
    while (nbits < n) {
      int b = s->next();
      if (b < 0) return false;
      acc |= (uint32_t)b << nbits;
      nbits += 8;
    }
    return true;
  }
  int bits(int n) {           // n bits, LSB-first value; -1 on EOF
    if (!ensure(n)) return -1;
    int v = (int)(acc & ((1u << n) - 1));
    acc >>= n;
    nbits -= n;
    return v;
  }
  void align() {
    int k = nbits & 7;
    acc >>= k;
    nbits -= k;
  }
};

// ---------------------------------------------------------------------------
// Canonical Huffman tables (RFC 1951)
// ---------------------------------------------------------------------------
// N = alphabet size (288 literal/length, 30 distance, 19 code-length),
// LB = lookup bits: each table only takes the static RAM its alphabet needs
// (static RAM is heap the fetch does not have on the ESP8266).
template <int N, int LB>
struct Huff {
  uint8_t  len[N];            // length of each symbol
  uint16_t sym[N];            // symbols sorted by (length, symbol) = canonical order
  uint16_t count[16] = {0};
  uint16_t firstCode[16];     // first canonical code of each length
  uint16_t firstIdx[16];      // index in sym[] of the first symbol of each length
  int      n = 0, maxBits = 0, lbits = 0;
  int16_t  look[1 << LB];     // short codes, padded canonical keys

  // Returns false for a set of lengths that is not a valid prefix code:
  // a length above 15, or an over-subscribed code (more codes of some
  // length than fit). Such codes would index past the lookup table below.
  // Incomplete codes are accepted (RFC 1951 allows them, e.g. a single
  // distance code): their unused bit patterns decode as errors.
  bool build(const uint8_t* lengths, int n_) {
    if (n_ < 0 || n_ > N) return false;
    n = n_;
    memset(count, 0, sizeof count);
    for (int i = 0; i < n; i++) {
      if (lengths[i] > 15) return false;
      len[i] = lengths[i];
      if (len[i]) count[len[i]]++;
    }
    int left = 1;                       // Kraft: code space left at each length
    for (int b = 1; b < 16; b++) {
      left <<= 1;
      left -= count[b];
      if (left < 0) return false;       // over-subscribed
    }
    // First code and first sym[] slot of each length (RFC 1951 3.2.2).
    uint16_t c = 0, idx = 0;
    maxBits = 0;
    for (int b = 1; b < 16; b++) {
      firstCode[b] = c;
      firstIdx[b] = idx;
      c = (uint16_t)((c + count[b]) << 1);
      idx = (uint16_t)(idx + count[b]);
      if (count[b]) maxBits = b;
    }
    // One pass over the symbols, in order: each takes the next code and the
    // next sym[] slot of its length (next_code[len]++), so building a table
    // is O(n + lookup size). (It used to compute each code by counting the
    // symbols before it: O(n^2) per table, for every block of the stream.)
    uint16_t nextCode[16], nextIdx[16];
    memcpy(nextCode, firstCode, sizeof nextCode);
    memcpy(nextIdx, firstIdx, sizeof nextIdx);
    lbits = maxBits < LB ? maxBits : LB;
    for (int i = 0; i < (1 << lbits); i++) look[i] = -1;
    for (int i = 0; i < n; i++) {
      const int l = len[i];
      if (!l) continue;
      sym[nextIdx[l]++] = (uint16_t)i;
      uint16_t code = nextCode[l]++;
      if (l > lbits) continue;
      // lookup: codes <= lbits, padded canonical keys
      int step = 1 << (lbits - l);
      for (int pad = 0; pad < step; pad++)
        look[(code << (lbits - l)) | pad] = (int16_t)((l << 9) | i);
    }
    return true;
  }

  template <class BitR> int dec(BitR& br) {
    if (!br.ensure(lbits)) return -1;
    uint32_t saveAcc = br.acc;          // full state before the lookahead
    int saveNbits = br.nbits;
    uint32_t v = saveAcc & ((1u << lbits) - 1);
    uint32_t vr = 0;                    // reversed lookahead: the code arrives MSB-first
    for (int i = 0; i < lbits; i++) vr = (vr << 1) | ((v >> i) & 1);
    int e = look[vr];
    if (e >= 0) {
      int l = e >> 9;                   // consume only the code's bits
      br.acc = saveAcc >> l;
      br.nbits = saveNbits - l;
      return e & 0x1FF;
    }
    if (lbits == maxBits) return -1;    // complete table: invalid code
    // slow path: restore the full state, read bit by bit
    br.acc = saveAcc;
    br.nbits = saveNbits;
    uint32_t c = 0;
    for (int b = 1; b <= maxBits; b++) {
      if (!br.ensure(1)) return -1;
      c = (c << 1) | (br.acc & 1);
      br.acc >>= 1;
      br.nbits--;
      if (count[b] && c >= firstCode[b] && c < firstCode[b] + count[b])
        return sym[firstIdx[b] + (int)(c - firstCode[b])];
    }
    return -1;
  }
};

// Each table fits its alphabet. Callers keep the tables on the heap:
// the ESP8266 cont stack is about 4 KB.
// Code-length codes are at most 7 bits long: a 7-bit lookup covers them all.
typedef Huff<288, 8> HuffLit;
typedef Huff<30, 8>  HuffDist;
typedef Huff<19, 7>   HuffClh;


// ---------------------------------------------------------------------------
// Fixed tables and length/distance bases (RFC 1951)
// ---------------------------------------------------------------------------
// In flash (PROGMEM, no RAM on the ESP8266), read a byte at a time: a 16-bit
// load from flash raises LoadStoreError there.
static inline uint16_t flashU16(const uint16_t* p) {
  uint16_t v;
  memcpy_P(&v, p, sizeof v);
  return v;
}

static const uint16_t kLenBase[29] PROGMEM = {
  3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258
};
static const uint8_t kLenExtra[29] PROGMEM = {
  0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
};
static const uint16_t kDistBase[30] PROGMEM = {
  1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
};
static const uint8_t kDistExtra[30] PROGMEM = {
  0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
};

// Fixed-code lengths (RFC 1951 3.2.6), into the caller's arrays.
static inline void fixedInit(uint8_t* fixLit, uint8_t* fixDist) {
  for (int i = 0; i < 144; i++) fixLit[i] = 8;
  for (int i = 144; i < 256; i++) fixLit[i] = 9;
  for (int i = 256; i < 280; i++) fixLit[i] = 7;
  for (int i = 280; i < 288; i++) fixLit[i] = 8;
  for (int i = 0; i < 30; i++) fixDist[i] = 5;
}

template <class BitR, class Output>
static bool inflate(BitR& br, Output& q, HuffLit& lit, HuffDist& dist, HuffClh& clh) {
  // Code lengths of a block: read from the stream (dynamic) or the fixed set.
  uint8_t lengths[288 + 32];
  // lit/dist currently hold the fixed tables: a run of fixed blocks builds
  // them once per decode, not once per block (a stream of empty fixed blocks
  // up to the download cap is ~200,000 blocks). A dynamic block overwrites
  // them and clears the flag. No extra RAM: the same two tables.
  bool fixedBuilt = false;
  uint16_t tick = 0;
  while (true) {
    if (decodeTick(tick, q)) return false;
    int bfinal = br.bits(1);
    int btype = br.bits(2);
    if (bfinal < 0 || btype < 0) return false;

    HuffLit* L;
    HuffDist* D;
    if (btype == 0) {
      br.align();
      int ln = br.bits(16);
      int nln = br.bits(16);
      if (ln < 0 || nln < 0 || ln != (nln ^ 0xFFFF)) return false;
      for (int i = 0; i < ln; i++) {
        int b = br.bits(8);
        if (b < 0) return false;
        q.byte((uint8_t)b);
        if (q.bad) return false;
        if (decodeTick(tick, q)) return false;
      }
    } else {
      if (btype == 1) {
        if (!fixedBuilt) {
          fixedInit(lengths, lengths + 288);
          if (!lit.build(lengths, 288) || !dist.build(lengths + 288, 30)) return false;
          fixedBuilt = true;
        }
        L = &lit;
        D = &dist;
      } else if (btype == 2) {
        int hlit = br.bits(5);
        int hdist = br.bits(5);
        int hclen = br.bits(4);
        if (hlit < 0 || hdist < 0 || hclen < 0) return false;
        hlit += 257;
        hdist += 1;
        hclen += 4;
        // RFC 1951: at most 286 literal/length and 30 distance codes (the
        // 5-bit fields can say 288 and 32; symbols 286-287 and 30-31 have
        // no base in the tables below).
        if (hlit > 286 || hdist > 30) return false;
        static const uint8_t kOrder[19] PROGMEM = {
          16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
        };
        uint8_t clen[19];
        memset(clen, 0, sizeof clen);
        for (int i = 0; i < hclen; i++) {
          int v = br.bits(3);
          if (v < 0) return false;
          clen[pgm_read_byte(&kOrder[i])] = (uint8_t)v;
        }
        if (!clh.build(clen, 19)) return false;
        int nl = 0;
        while (nl < hlit + hdist) {
          int s = clh.dec(br);
          if (s < 0) return false;
          if (s < 16) {
            lengths[nl++] = (uint8_t)s;
          } else if (s == 16) {
            if (nl == 0) return false;  // "repeat the previous length" with none yet
            int r = br.bits(2) + 3;
            if (r < 3 || nl + r > hlit + hdist) return false;
            uint8_t pv = lengths[nl - 1];
            for (int k = 0; k < r; k++) lengths[nl++] = pv;
          } else if (s == 17) {
            int r = br.bits(3) + 3;
            if (r < 3 || nl + r > hlit + hdist) return false;
            for (int k = 0; k < r; k++) lengths[nl++] = 0;
          } else if (s == 18) {
            int r = br.bits(7) + 11;
            if (r < 11 || nl + r > hlit + hdist) return false;
            for (int k = 0; k < r; k++) lengths[nl++] = 0;
          } else {
            return false;
          }
        }
        if (lengths[256] == 0) return false;   // no end-of-block code
        fixedBuilt = false;                     // lit/dist are rebuilt for this block
        if (!lit.build(lengths, hlit) || !dist.build(lengths + hlit, hdist)) return false;
        L = &lit;
        D = &dist;
      } else {
        return false;
      }

      while (true) {
        if (decodeTick(tick, q)) return false;
        int s = L->dec(br);
        if (s < 0) return false;
        if (s < 256) {
          q.byte((uint8_t)s);
          if (q.bad) return false;
        } else if (s == 256) {
          break;
        } else {
          int sym = s - 257;
          if (sym > 28) return false;   // 286, 287: no length
          int le = br.bits(pgm_read_byte(&kLenExtra[sym]));
          if (le < 0) return false;
          le += flashU16(&kLenBase[sym]);
          int dsym = D->dec(br);
          if (dsym < 0 || dsym > 29) return false;   // 30, 31: no distance
          int d = br.bits(pgm_read_byte(&kDistExtra[dsym]));
          if (d < 0) return false;
          d += flashU16(&kDistBase[dsym]);
          if (!copyBytes(q, d, le)) return false;
        }
      }
    }
    if (bfinal) return true;
  }
}
}
