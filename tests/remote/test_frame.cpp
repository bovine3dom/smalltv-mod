#include "RemoteFrame.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <vector>

static unsigned pixels;
static std::vector<uint8_t> rgb;

static void draw(int y, uint16_t* row) {
  assert(y >= 0 && y < 240 && pixels == 240u * y);
  for (int x = 0; x < 240; x++, pixels++) {
    const uint8_t* src = &rgb[3 * pixels];
    const uint16_t expected = (src[0] / 8) * 2048 + (src[1] / 4) * 32 + src[2] / 8;
    assert(row[x] == expected);
  }
}

int main(int argc, char** argv) {
  assert(argc == 3 || argc == 4);
  std::ifstream file(argv[1], std::ios::binary);
  std::vector<uint8_t> png((std::istreambuf_iterator<char>(file)), {});
  std::ifstream reference(argv[2], std::ios::binary);
  rgb.assign(std::istreambuf_iterator<char>(reference), {});
  assert(rgb.size() == 240 * 240 * 3);
  assert(png.size() > 57 && png.size() <= remote::Frame::limit);
  remote::Frame frame;
  size_t offset = 0;
  auto read = [&](uint8_t* dst, size_t n) {
    if (offset + n > png.size()) return false;
    memcpy(dst, png.data() + offset, n);
    offset += n;
    return true;
  };
  assert(!frame.receive(-1, read));
  assert(!frame.receive(24001, read));
  assert(offset == 0);
  assert(frame.receive(png.size(), read));
  if (argc == 4) {
    // All PNG chunk CRCs pass, but the zlib stream is invalid.
    assert(!frame.display(draw));
    assert(!strcmp(frame.error(), "Bad PNG stream"));
    assert(pixels == 0);
    puts("Rejected invalid image data before the first pixel");
    return 0;
  }
  assert(frame.display(draw));
  assert(pixels == 240 * 240);
  printf("Verified %zu bytes against %u RGB565 pixels\n", png.size(), pixels);

  pixels = 0;
  remote::Frame restored;
  auto restore = [&](uint8_t* dst, size_t n) {
    memcpy(dst, frame.payload(), n);
    return true;
  };
  assert(restored.restore(frame.size(), restore));
  assert(restored.display(draw) && pixels == 240 * 240);
  pixels = 0;
  assert(restored.restore(frame.size() - 3, restore));
  assert(!restored.display(draw) && pixels == 0);
  assert(!restored.restore(24001, restore));
  puts("Snapshot recovery and corrupt snapshot checks passed");
  offset = 0;
  assert(!frame.receive(png.size() - 1, read));
  assert(!frame.receive(png.size(), [](uint8_t*, size_t) { return false; }));
  offset = 0;
  png[png.size()/2] ^= 1;
  assert(!frame.receive(png.size(), read));
  assert(!frame.display(draw));
  assert(pixels == 0);
  puts("Size limits and incomplete or damaged frame checks passed");
}
