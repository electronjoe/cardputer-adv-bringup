#include "check.hpp"
#include "sim/png.hpp"

TEST(crc32_known_vector) {
  const char* s = "123456789";
  CHECK_EQ(png::crc32(reinterpret_cast<const uint8_t*>(s), 9), 0xCBF43926u);
}

TEST(roundtrip) {
  png::Image img;
  img.width = 300;  // > 65535 raw bytes, so multiple stored blocks
  img.height = 100;
  img.rgb.resize(300 * 100 * 3);
  for (std::size_t i = 0; i < img.rgb.size(); ++i) img.rgb[i] = static_cast<uint8_t>(i * 7);
  png::Image back;
  CHECK(png::decode(png::encode(img), back));
  CHECK_EQ(back.width, 300);
  CHECK_EQ(back.height, 100);
  CHECK(back.rgb == img.rgb);
}

TEST(encoding_is_deterministic) {
  png::Image img;
  img.width = 4;
  img.height = 4;
  img.rgb.assign(4 * 4 * 3, 0x42);
  CHECK(png::encode(img) == png::encode(img));
}

TEST(scale_nearest_neighbour) {
  png::Image img;
  img.width = 2;
  img.height = 1;
  img.rgb = {255, 0, 0, 0, 0, 255};
  const png::Image s = png::scale(img, 3);
  CHECK_EQ(s.width, 6);
  CHECK_EQ(s.height, 3);
  CHECK_EQ(int(s.rgb[(2 * 6 + 2) * 3]), 255);      // red block
  CHECK_EQ(int(s.rgb[(2 * 6 + 3) * 3 + 2]), 255);  // blue block
}

TEST(rejects_garbage) {
  png::Image out;
  CHECK(!png::decode({1, 2, 3}, out));
}
