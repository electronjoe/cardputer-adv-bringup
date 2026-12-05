#include "png.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace png {
namespace {

const uint8_t kSignature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};

void put32(std::vector<uint8_t>& v, uint32_t x) {
  v.push_back(static_cast<uint8_t>(x >> 24));
  v.push_back(static_cast<uint8_t>(x >> 16));
  v.push_back(static_cast<uint8_t>(x >> 8));
  v.push_back(static_cast<uint8_t>(x));
}

uint32_t get32(const uint8_t* p) {
  return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | p[3];
}

void chunk(std::vector<uint8_t>& out, const char type[4], const std::vector<uint8_t>& data) {
  put32(out, static_cast<uint32_t>(data.size()));
  const std::size_t start = out.size();
  out.insert(out.end(), type, type + 4);
  out.insert(out.end(), data.begin(), data.end());
  put32(out, crc32(out.data() + start, out.size() - start));
}

uint32_t adler32(const std::vector<uint8_t>& data) {
  uint32_t a = 1, b = 0;
  for (uint8_t byte : data) {
    a = (a + byte) % 65521;
    b = (b + a) % 65521;
  }
  return (b << 16) | a;
}

}  // namespace

uint32_t crc32(const uint8_t* data, std::size_t len) {
  static uint32_t table[256];
  static bool ready = false;
  if (!ready) {
    for (uint32_t n = 0; n < 256; ++n) {
      uint32_t c = n;
      for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      table[n] = c;
    }
    ready = true;
  }
  uint32_t c = 0xFFFFFFFFu;
  for (std::size_t i = 0; i < len; ++i) c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
  return c ^ 0xFFFFFFFFu;
}

std::vector<uint8_t> encode(const Image& img) {
  // Raw scanlines, each prefixed with filter type 0.
  const std::size_t stride = static_cast<std::size_t>(img.width) * 3;
  std::vector<uint8_t> raw;
  raw.reserve((stride + 1) * img.height);
  for (int y = 0; y < img.height; ++y) {
    raw.push_back(0);
    const uint8_t* row = img.rgb.data() + y * stride;
    raw.insert(raw.end(), row, row + stride);
  }

  // zlib stream of stored deflate blocks (max 65535 bytes each).
  std::vector<uint8_t> z = {0x78, 0x01};
  std::size_t pos = 0;
  do {
    const std::size_t n = std::min<std::size_t>(65535, raw.size() - pos);
    const bool last = pos + n == raw.size();
    z.push_back(last ? 1 : 0);
    z.push_back(static_cast<uint8_t>(n));
    z.push_back(static_cast<uint8_t>(n >> 8));
    z.push_back(static_cast<uint8_t>(~n));
    z.push_back(static_cast<uint8_t>(~n >> 8));
    z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + n);
    pos += n;
  } while (pos < raw.size());
  put32(z, adler32(raw));

  std::vector<uint8_t> out(kSignature, kSignature + 8);
  std::vector<uint8_t> ihdr;
  put32(ihdr, static_cast<uint32_t>(img.width));
  put32(ihdr, static_cast<uint32_t>(img.height));
  ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});  // 8-bit, truecolour, deflate, filter 0, no interlace
  chunk(out, "IHDR", ihdr);
  chunk(out, "IDAT", z);
  chunk(out, "IEND", {});
  return out;
}

bool decode(const std::vector<uint8_t>& b, Image& out) {
  if (b.size() < 8 || std::memcmp(b.data(), kSignature, 8) != 0) return false;
  std::vector<uint8_t> z;
  int w = 0, h = 0;
  std::size_t p = 8;
  while (p + 12 <= b.size()) {
    const uint32_t len = get32(&b[p]);
    if (p + 12 + len > b.size()) return false;
    const uint8_t* type = &b[p + 4];
    const uint8_t* data = &b[p + 8];
    if (std::memcmp(type, "IHDR", 4) == 0) {
      if (len != 13 || data[8] != 8 || data[9] != 2 || data[12] != 0) return false;
      w = static_cast<int>(get32(data));
      h = static_cast<int>(get32(data + 4));
    } else if (std::memcmp(type, "IDAT", 4) == 0) {
      z.insert(z.end(), data, data + len);
    }
    p += 12 + len;
  }
  if (w <= 0 || h <= 0 || z.size() < 6) return false;

  std::vector<uint8_t> raw;
  std::size_t q = 2;  // skip zlib header
  for (;;) {
    if (q + 5 > z.size()) return false;
    const uint8_t hdr = z[q];
    if ((hdr & 0x06) != 0) return false;  // only stored blocks
    const std::size_t n = z[q + 1] | (z[q + 2] << 8);
    q += 5;
    if (q + n > z.size()) return false;
    raw.insert(raw.end(), z.begin() + q, z.begin() + q + n);
    q += n;
    if (hdr & 1) break;
  }

  const std::size_t stride = static_cast<std::size_t>(w) * 3;
  if (raw.size() != (stride + 1) * h) return false;
  out.width = w;
  out.height = h;
  out.rgb.clear();
  out.rgb.reserve(stride * h);
  for (int y = 0; y < h; ++y) {
    const uint8_t* row = raw.data() + y * (stride + 1);
    if (row[0] != 0) return false;  // only filter 0
    out.rgb.insert(out.rgb.end(), row + 1, row + 1 + stride);
  }
  return true;
}

Image scale(const Image& img, int f) {
  Image out;
  out.width = img.width * f;
  out.height = img.height * f;
  out.rgb.resize(static_cast<std::size_t>(out.width) * out.height * 3);
  for (int y = 0; y < out.height; ++y) {
    for (int x = 0; x < out.width; ++x) {
      const uint8_t* src = &img.rgb[((y / f) * img.width + (x / f)) * 3];
      std::memcpy(&out.rgb[(static_cast<std::size_t>(y) * out.width + x) * 3], src, 3);
    }
  }
  return out;
}

bool write_file(const std::string& path, const std::vector<uint8_t>& bytes) {
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return false;
  const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
  return std::fclose(f) == 0 && ok;
}

bool read_file(const std::string& path, std::vector<uint8_t>& bytes) {
  FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) return false;
  bytes.clear();
  uint8_t buf[65536];
  std::size_t n;
  while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) bytes.insert(bytes.end(), buf, buf + n);
  std::fclose(f);
  return true;
}

}  // namespace png
