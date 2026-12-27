// SPDX-License-Identifier: LGPL-2.1-or-later
#include "p30-isp.h"
#include <chrono>

// Exercise each CSI-2 order without opening a sensor or saving images.
int main() {
  constexpr unsigned w = 960, h = 540;
  std::vector<unsigned char> raw(w * h * 5 / 4), nv;
  unsigned formats[] = {V4L2_PIX_FMT_SBGGR10P, V4L2_PIX_FMT_SGBRG10P,
                        V4L2_PIX_FMT_SGRBG10P, V4L2_PIX_FMT_SRGGB10P};
  for (unsigned phase = 0; phase < 4; phase++) {
    P30Isp isp;
    auto start = std::chrono::steady_clock::now();
    for (unsigned i = 0; i < 60; i++) {
      for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < w; x += 4) {
          unsigned c = (i + x / (w / 4)) % 4;
          for (unsigned j = 0; j < 4; j++) {
            unsigned channel = ((y ^ (phase >> 1)) & 1) + ((j ^ phase) & 1);
            raw[(y * w + x) * 5 / 4 + j] = (c == 3 || c == channel) ? 212 : 24;
          }
        }
      if (!isp.process(raw.data(), w * 5 / 4, w, h, formats[phase], nv))
        return 1;
      for (unsigned k = 0; k < 4; k++) {
        unsigned pos = w * h + 32 * w + 64 + k * w / 4;
        int u = nv[pos], v = nv[pos + 1];
        bool ok[] = {u > 160 && v < 135, u < 110 && v < 110, u < 135 && v > 160,
                     u >= 120 && u <= 136 && v >= 120 && v <= 136};
        if (!ok[(i + k) % 4]) {
          fprintf(stderr, "phase %u frame %u block %u U=%d V=%d\n", phase, i, k,
                  u, v);
          return 2;
        }
      }
    }
    printf("phase %u 60 frames %.2f ms/frame\n", phase,
           std::chrono::duration<double, std::milli>(
               std::chrono::steady_clock::now() - start)
                   .count() /
               60);
  }
}