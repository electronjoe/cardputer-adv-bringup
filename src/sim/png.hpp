// Minimal, dependency-free PNG writer/reader for 8-bit RGB images.
//
// The writer uses uncompressed ("stored") deflate blocks and filter 0, so the
// output is a deterministic function of the pixels: identical pixels give
// identical bytes. Golden-image tests compare files byte-for-byte.
//
// The reader only understands what the writer produces (stored blocks,
// filter 0, RGB8). It exists so failing tests can draw a diff image.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace png {

struct Image {
  int width = 0;
  int height = 0;
  std::vector<uint8_t> rgb;  // width * height * 3, row-major
};

std::vector<uint8_t> encode(const Image& img);
bool decode(const std::vector<uint8_t>& bytes, Image& out);

// Nearest-neighbour upscale, for human viewing.
Image scale(const Image& img, int factor);

bool write_file(const std::string& path, const std::vector<uint8_t>& bytes);
bool read_file(const std::string& path, std::vector<uint8_t>& bytes);

uint32_t crc32(const uint8_t* data, std::size_t len);

}  // namespace png
