// Damaged encrypted files. Nothing but the text that was encrypted may ever come out of them.
#include "crypt.h"
#include "fuzz.h"

using namespace ded;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* bytes, size_t size) {
    FuzzedDataProvider input(bytes, size);
    // A new key each time: the fuzzer remembers what the program compared, so with the same key it once
    // put a good encrypted text of an earlier run in place of the damaged one
    static uint64_t run = 0;
    Bytes key_text = std::to_string(++run);
    key_text.resize(16, '.');
    const crypt::Secret key{ByteView(key_text)};
    const int kind = input.ConsumeIntegralInRange(0, 2);
    if (kind == 0) {  // the header, without trying a password: that takes time on purpose
        const Bytes data = input.ConsumeRemainingBytesAsString();
        crypt::is_encrypted(data);
        try {
            crypt::describe(data);
            const crypt::Header header(data);
            REQUIRE(header.signed_part().size() + header.payload().size() <= data.size());
            header.scrypt();
            header.verify(key);
        } catch (const crypt::Error&) {  // NOLINT: the usual end
        }
        return 0;
    }
    Bytes plain = input.ConsumeRandomLengthString(4096);
    if (input.ConsumeBool()) {  // around the borders of the pieces
        plain.resize(crypt::kChunk * input.ConsumeIntegralInRange<size_t>(1, 2) +
                     input.ConsumeIntegralInRange<size_t>(0, 4) - 2);
    }
    const Bytes good = crypt::seal_payload(key, plain);
    REQUIRE(crypt::open_payload(key, good) == plain);
    Bytes bad = good;
    for (int i = input.ConsumeIntegralInRange(0, 4); i > 0; --i) {
        const size_t at = input.ConsumeIntegralInRange<size_t>(0, bad.size());
        switch (input.ConsumeIntegralInRange(0, 3)) {
            case 0:
                bad.resize(at);
                break;
            case 1:
                bad.insert(at, input.ConsumeRandomLengthString(40));
                break;
            case 2:
                bad.erase(at, input.ConsumeIntegralInRange<size_t>(0, crypt::kChunk + 20));
                break;
            default:
                if (at < bad.size()) {
                    bad[at] = static_cast<char>(bad[at] ^ input.ConsumeIntegralInRange(1, 127));
                }
        }
    }
    try {
        REQUIRE(crypt::open_payload(key, bad) == plain);
        REQUIRE(bad == good);
    } catch (const crypt::Damaged& damaged) {
        REQUIRE(bad != good);
        REQUIRE(plain.starts_with(damaged.plain));
    } catch (const crypt::Error&) {
        REQUIRE(bad != good);
    }
    return 0;
}
