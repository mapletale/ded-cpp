#include "sha1.h"

#include <array>
#include <bit>
#include <cstdint>

namespace ded {

std::string sha1_hex(ByteView data) {
    std::array<uint32_t, 5> state{0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    Bytes padded(data);
    padded += '\x80';
    padded.append((120 - padded.size() % 64) % 64, '\0');
    const uint64_t bits = uint64_t{data.size()} * 8;
    for (int shift = 56; shift >= 0; shift -= 8) {
        padded += static_cast<char>((bits >> static_cast<unsigned>(shift)) & 0xFFU);
    }
    for (size_t block = 0; block < padded.size(); block += 64) {
        std::array<uint32_t, 80> words{};
        for (size_t i = 0; i < 64; ++i) {
            words[i / 4] = (words[i / 4] << 8U) | static_cast<unsigned char>(padded[block + i]);
        }
        for (size_t i = 16; i < 80; ++i) {
            words[i] = std::rotl(words[i - 3] ^ words[i - 8] ^ words[i - 14] ^ words[i - 16], 1);
        }
        auto [a, b, c, d, e] = state;
        for (size_t i = 0; i < 80; ++i) {
            uint32_t mix = 0;
            if (i < 20) {
                mix = ((b & c) | (~b & d)) + 0x5A827999;
            } else if (i < 40) {
                mix = (b ^ c ^ d) + 0x6ED9EBA1;
            } else if (i < 60) {
                mix = ((b & c) | (b & d) | (c & d)) + 0x8F1BBCDC;
            } else {
                mix = (b ^ c ^ d) + 0xCA62C1D6;
            }
            const uint32_t next = std::rotl(a, 5) + mix + e + words[i];
            e = d;
            d = c;
            c = std::rotl(b, 30);
            b = a;
            a = next;
        }
        state = {state[0] + a, state[1] + b, state[2] + c, state[3] + d, state[4] + e};
    }
    std::string out;
    for (const uint32_t word : state) {
        for (int shift = 28; shift >= 0; shift -= 4) {
            out += "0123456789abcdef"[(word >> static_cast<unsigned>(shift)) & 15U];
        }
    }
    return out;
}

}  // namespace ded
