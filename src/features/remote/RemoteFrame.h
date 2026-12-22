#pragma once
#include "../Deflate.h"
#include <memory>
#include <new>

namespace remote {
class Frame {
 public:
  static const size_t limit = 24000;
  using Draw = void (*)(int y, uint16_t* pixels);
  const char* error() const { return error_; }
  bool received() const { return size_ != 0; }
  const uint8_t* payload() const { return data_.get(); }
  size_t size() const { return size_; }

  // Snapshots contain the concatenated IDAT bytes. display() still checks
  // the zlib checksum and every scanline before writing to the display.
  template <class Read>
  bool restore(size_t size, Read read) {
    size_ = 0;
    if (size < 7 || size > limit) return false;
    data_.reset(new (std::nothrow) uint8_t[size]);
    if (!data_ || !read(data_.get(), size)) return false;
    size_ = size;
    return true;
  }

  template <class Read>
  bool receive(int length, Read read) {
    size_ = 0;
    error_ = "Check PNG size";
    if (length < 57 || length > (int)limit) return false;
    error_ = "Low RAM: download";
    data_.reset(new (std::nothrow) uint8_t[length]);
    if (!data_) return false;
    error_ = "Incomplete download";
    for (int pos = 0; pos < length; pos += 1024) {
      size_t n = length - pos;
      if (!read(data_.get() + pos, n > 1024 ? 1024 : n)) return false;
    }
    error_ = "Need 240x240 RGB PNG";
    size_ = collectData(data_.get(), length);
    return size_ != 0;
  }

  // Allocate once for both passes. Validate every row and the checksum before
  // writing to the screen. A failed download leaves the last image intact.
  bool display(Draw draw) {
    if (!size_ || !draw) return false;
    error_ = "Low RAM: PNG";
    static_assert(sizeof(Decoder) <= 2304, "Keep PNG workspace allocations small");
    static_assert(sizeof(smalltv_deflate::HuffLit) <= 2048, "Keep Huffman tables small");
    std::unique_ptr<Decoder> decoder(new (std::nothrow) Decoder);
    if (!decoder || !decoder->allocate()) return false;
    error_ = "Bad PNG stream";
    if (!decoder->decode(data_.get(), size_, nullptr)) return false;
    error_ = "PNG draw failed";
    return decoder->decode(data_.get(), size_, draw);
  }

 private:
  std::unique_ptr<uint8_t[]> data_;
  size_t size_ = 0;
  const char* error_ = "No PNG";

  static uint32_t be32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
  }

  static uint32_t crc(const uint8_t* p, size_t n) {
    uint32_t v = 0xffffffffu;
    while (n--) {
      v ^= *p++;
      for (int i = 0; i < 8; ++i) v = (v >> 1) ^ ((v & 1) ? 0xedb88320u : 0);
    }
    return ~v;
  }

  // Compact the IDAT payloads in place. The write cursor stays behind the
  // chunk under inspection, including when a PNG uses many short chunks.
  static size_t collectData(uint8_t* p, size_t length) {
    static const uint8_t header[] = {
      137,80,78,71,13,10,26,10, 0,0,0,13, 'I','H','D','R',
      0,0,0,240, 0,0,0,240, 8,2,0,0,0
    };
    if (memcmp(p, header, sizeof header)) return 0;
    size_t used = 0;
    for (size_t pos = 8; length - pos >= 12;) {
      uint32_t n = be32(p + pos);
      if (n > length - pos - 12) return 0;
      const uint8_t* type = p + pos + 4;
      if (crc(type, n + 4) != be32(type + 4 + n)) return 0;
      if (!memcmp(type, "IEND", 4)) return n == 0 && pos + 12 == length ? used : 0;
      if (!memcmp(type, "IDAT", 4)) {
        memmove(p + used, type + 4, n);
        used += n;
      } else if (pos != 8 && !(type[0] & 32)) return 0;
      pos += 12 + n;
    }
    return 0;
  }

  struct Source {
    const uint8_t* p;
    const uint8_t* end;
    int next() { return p == end ? -1 : *p++; }
  };

  struct Decoder {
    // A single 46 KB allocation can fail after TLS even with 70 KB free.
    // Split the entire 32 KB DEFLATE history into independent 2 KB blocks.
    std::unique_ptr<uint8_t[]> blocks[16];
    std::unique_ptr<smalltv_deflate::HuffLit> lit;
    std::unique_ptr<smalltv_deflate::HuffDist> dist;
    std::unique_ptr<smalltv_deflate::HuffClh> clh;
    uint8_t rgb[2][720];
    uint16_t pixels[240];
    unsigned pos, y, col, filter;
    uint32_t a, b;
    Draw draw;
    bool bad;

    bool allocate() {
      for (auto& block : blocks) {
        block.reset(new (std::nothrow) uint8_t[2048]);
        if (!block) return false;
      }
      lit.reset(new (std::nothrow) smalltv_deflate::HuffLit);
      dist.reset(new (std::nothrow) smalltv_deflate::HuffDist);
      clh.reset(new (std::nothrow) smalltv_deflate::HuffClh);
      return lit && dist && clh;
    }

    uint8_t& history(unsigned i) { return blocks[(i >> 11) & 15][i & 2047]; }

    friend bool copyBytes(Decoder& d, int distance, int length) {
      if (distance <= 0 || (unsigned)distance > d.pos || distance > 32768) return false;
      while (length--) {
        d.byte(d.history(d.pos - distance));
        if (d.bad) return false;
      }
      return true;
    }

    friend bool decodeTick(uint16_t& tick, Decoder&) {
      if (++tick == 1024) { tick = 0; yield(); }
      return false;
    }

    void byte(uint8_t v) {
      if (y >= 240) { bad = true; return; }
      history(pos++) = v;
      a += v;
      if (a >= 65521) a -= 65521;
      b += a;
      if (b >= 65521) b -= 65521;
      if (col++ == 0) {
        filter = v;
        bad = filter > 4;
        return;
      }
      if (draw) {
        uint8_t* row = rgb[y & 1];
        const uint8_t* prev = rgb[(y & 1) ^ 1];
        unsigned x = col - 2;
        int left = x >= 3 ? row[x - 3] : 0, up = prev[x];
        if (filter == 1) v += left;
        if (filter == 2) v += up;
        if (filter == 3) v += (left + up) / 2;
        if (filter == 4) {
          int corner = x >= 3 ? prev[x - 3] : 0;
          int p = left + up - corner;
          int dl = abs(p - left), du = abs(p - up), dc = abs(p - corner);
          v += dl <= du && dl <= dc ? left : du <= dc ? up : corner;
        }
        row[x] = v;
        if (col == 721) {
          for (int i = 0; i < 240; ++i, row += 3)
            pixels[i] = ((row[0] & 0xf8) << 8) | ((row[1] & 0xfc) << 3) | (row[2] >> 3);
          draw(y, pixels);
        }
      }
      if (col == 721) { col = 0; ++y; }
    }

    bool decode(const uint8_t* data, size_t n, Draw callback) {
      if (n < 7 || (data[0] & 15) != 8 || data[0] > 0x78 || (data[1] & 32) ||
          ((data[0] << 8) + data[1]) % 31) return false;
      Source src{data + 2, data + n};
      smalltv_deflate::Reader<Source> bits;
      bits.s = &src;
      draw = callback;
      pos = y = col = b = 0;
      a = 1;
      bad = false;
      memset(rgb[1], 0, sizeof rgb[1]);
      if (!smalltv_deflate::inflate(bits, *this, *lit, *dist, *clh) || y != 240) return false;
      bits.align();
      return (src.end - src.p) * 8 + bits.nbits == 32 && be32(src.end - 4) == ((b << 16) | a);
    }
  };
};
}  // namespace remote
