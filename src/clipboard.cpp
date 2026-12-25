#include "clipboard.h"

#include <cstdint>

namespace ded::clipboard {
namespace {

constexpr size_t kLongest = 100'000;

Bytes base64(ByteView data) {
    static constexpr ByteView kDigits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    Bytes out;
    for (size_t i = 0; i < data.size(); i += 3) {
        uint32_t bits = 0;
        for (size_t k = 0; k < 3; ++k) {
            bits = (bits << 8U) | (i + k < data.size() ? static_cast<unsigned char>(data[i + k]) : 0U);
        }
        for (size_t k = 0; k < 4; ++k) {
            out += i + k <= data.size() ? kDigits[(bits >> (18 - 6 * k)) & 63U] : '=';
        }
    }
    return out;
}

}  // namespace

Bytes terminal_sequence(const PackedText& text, bool inside_tmux) {
    if (text.size() >= kLongest) {
        return {};
    }
    const Bytes data = text.to_utf8();
    if (data.size() >= kLongest) {
        return {};
    }
    const Bytes command = "\x1b]52;c;" + base64(data) + "\x07";
    return inside_tmux ? "\x1bPtmux;\x1b" + command + "\x1b\\" : command;
}

}  // namespace ded::clipboard
