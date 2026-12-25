#include <doctest/doctest.h>

#include <set>

#include "crypt.h"
#include "helpers.h"

using namespace ded;
using crypt::Problem;

namespace {
constexpr ByteView kPassword = "correct horse Пароль";
constexpr ByteView kSecret = "secret text, секретный текст\n";

Bytes sealed(ByteView text = kSecret, ByteView password = kPassword, bool armored = false) {
    return crypt::Lock(password, {.work = 0, .armored = armored}).seal(text);
}

std::optional<Problem> problem_of(ByteView data, ByteView password = kPassword) {
    try {
        crypt::unlock(data, password);
        return std::nullopt;
    } catch (const crypt::Error& error) {
        return error.problem;
    }
}

struct DefaultWork {
    explicit DefaultWork(int work) { crypt::testing::set_default_work(work); }
    ~DefaultWork() { crypt::testing::set_default_work(10); }
};
}  // namespace

TEST_CASE("what is sealed can be opened") {
    std::mt19937 random(2);
    for (const size_t size : {size_t{0}, size_t{1}, crypt::kChunk - 1, crypt::kChunk, crypt::kChunk + 1,
                              3 * crypt::kChunk, 3 * crypt::kChunk + 7}) {
        for (const bool armored : {false, true}) {
            const Bytes text = random_bytes(random, size);
            const Bytes data = sealed(text, kPassword, armored);
            CHECK(crypt::is_encrypted(data));
            const crypt::Unlocked open = crypt::unlock(data, kPassword);
            CHECK((open.plain == text));
            CHECK(open.lock->armored() == armored);
        }
    }
}

TEST_CASE("every save has a new key and salt") {
    crypt::Lock lock(kPassword);
    std::set<Bytes> salts;
    std::set<Bytes> payloads;
    for (int i = 0; i < 4; ++i) {
        const crypt::Header header(lock.seal("same"));
        salts.insert(header.scrypt().salt);
        payloads.insert(Bytes(header.payload()));
    }
    CHECK(salts.size() == 4);
    CHECK(payloads.size() == 4);
}

TEST_CASE("recovery copies share a key, but never with the file") {
    crypt::Lock lock(kPassword);
    const Bytes a = lock.seal_copy("same");
    const Bytes b = lock.seal_copy("same");
    const crypt::Header first(a);
    const crypt::Header second(b);
    CHECK((first.signed_part() == second.signed_part()));
    CHECK((first.payload() != second.payload()));
    CHECK((crypt::Header(lock.seal("same")).signed_part() != first.signed_part()));
    CHECK(crypt::unlock(b, kPassword).plain == "same");
}

TEST_CASE("a wrong password") {
    CHECK(problem_of(sealed(), "other") == Problem::password);
    CHECK(problem_of(sealed(), "") == Problem::password);
}

TEST_CASE("a password in either form of Unicode") {
    const Bytes composed = "пароль й é";
    const Bytes apart = "пароль и\u0306 e\u0301";
    REQUIRE(composed != apart);
    CHECK_FALSE(problem_of(sealed("x", composed), apart));
    CHECK_FALSE(problem_of(sealed("x", apart), composed));
}

TEST_CASE("the password of an open file opens another one") {
    const auto first = crypt::unlock(sealed(), kPassword);
    CHECK(crypt::unlock(sealed("two"), *first.lock).plain == "two");
    CHECK_THROWS_AS(crypt::unlock(sealed("two", "other"), *first.lock), crypt::Error);
}

TEST_CASE("every changed byte is noticed") {
    for (const bool armored : {false, true}) {
        const Bytes data = sealed("short", kPassword, armored);
        for (size_t i = 0; i < data.size(); ++i) {
            for (const unsigned bit : {1U, 0x80U}) {
                Bytes bad = data;
                bad[i] = static_cast<char>(static_cast<unsigned char>(bad[i]) ^ bit);
                CAPTURE(i);
                // space around the armor may change without harm
                const bool outside = armored && i + 1 == data.size();
                CHECK((outside || !crypt::is_encrypted(bad) || problem_of(bad).has_value()));
            }
        }
    }
}

TEST_CASE("a file cut anywhere is never taken for a whole one") {
    const Bytes data = sealed("short");
    for (size_t size = 0; size < data.size(); ++size) {
        CAPTURE(size);
        const Bytes cut = data.substr(0, size);
        CHECK((!crypt::is_encrypted(cut) || problem_of(cut).has_value()));
    }
}

TEST_CASE("a damaged file gives back its start and keeps the password") {
    std::mt19937 random(3);
    const Bytes text = random_bytes(random, 5 * crypt::kChunk);
    Bytes data = sealed(text);
    SUBCASE("the end is missing") {
        data.resize(data.size() - 2 * crypt::kChunk);
    }
    SUBCASE("a byte in the fourth piece is wrong") {
        const size_t at = data.size() - crypt::kChunk - 100;
        data[at] = static_cast<char>(data[at] ^ 1);
    }
    try {
        crypt::unlock(data, kPassword);
        FAIL("no error");
    } catch (const crypt::Damaged& damaged) {
        CHECK((damaged.plain == text.substr(0, 3 * crypt::kChunk)));
        REQUIRE(damaged.lock);
        CHECK(crypt::unlock(damaged.lock->seal("new"), kPassword).plain == "new");
    }
}

TEST_CASE("a weak file is strengthened and a strong one stays") {
    const Bytes old = sealed();
    const DefaultWork work(11);
    const Bytes fresh = crypt::unlock(old, kPassword).lock->seal("x");
    CHECK(crypt::Header(fresh).scrypt().work == 11);
    crypt::testing::set_default_work(10);
    CHECK(crypt::Header(crypt::unlock(fresh, kPassword).lock->seal("x")).scrypt().work == 11);
}

TEST_CASE("the real cost of a password") {
    const DefaultWork work(0);
    const Bytes data = sealed();
    CHECK(crypt::Header(data).scrypt().work == 18);
    CHECK(crypt::describe(data) == "age v1, scrypt 2^18 (256 MB)");
}

TEST_CASE("a file cannot ask for too much memory") {
    const Bytes data = sealed();
    const auto with_work = [&](const Bytes& work) {
        Bytes changed = data;
        const size_t at = changed.find(" 10\n");
        REQUIRE(at != Bytes::npos);
        return changed.replace(at, 3, " " + work);
    };
    CHECK(problem_of(with_work("23")) == Problem::work);
    CHECK(problem_of(with_work("99999999999999999999")) == Problem::work);
    CHECK(problem_of(with_work("010")) == Problem::format);
    CHECK(problem_of(with_work("-1")) == Problem::format);
}

TEST_CASE("encryption that went wrong is not returned") {
    struct Reset {
        ~Reset() { crypt::testing::set_payload_hook(nullptr); }
    } const reset;
    crypt::Lock lock(kPassword);
    crypt::testing::set_payload_hook(
        [](Bytes& payload) { payload.back() = static_cast<char>(payload.back() ^ 1); });
    CHECK_THROWS_AS(lock.seal("text"), crypt::Error);
    CHECK_THROWS_AS(lock.seal_copy("text"), crypt::Error);
    crypt::testing::set_payload_hook(nullptr);
    CHECK(crypt::unlock(lock.seal("text"), kPassword).plain == "text");
}

TEST_CASE("a text about age is not an encrypted file") {
    CHECK_FALSE(crypt::is_encrypted("age-encryption.org/v1 is a format\n"));
    CHECK_FALSE(crypt::is_encrypted("age-encryption.org/v1\nis a format\n"));
    CHECK_FALSE(crypt::is_encrypted("age-encryption.org/v1"));
    CHECK_FALSE(crypt::is_encrypted(""));
    CHECK(crypt::is_encrypted("age-encryption.org/v2\nanything\n"));
    CHECK(problem_of("age-encryption.org/v2\nanything\n") == Problem::version);
}

TEST_CASE("random damage to a header never crashes") {
    std::mt19937 random(4);
    const Bytes good = sealed("short");
    static constexpr ByteView kPieces[] = {"\n", "-> ", "---", " ", "scrypt", "=", "-> X25519 a\n", "\r\n"};
    for (int i = 0; i < 20000; ++i) {
        Bytes data = good;
        for (unsigned change = 0; change < 1 + random() % 3; ++change) {
            const size_t at = random() % 170;
            switch (random() % 3) {
                case 0:
                    data.erase(at, random() % 9);
                    break;
                case 1:
                    data.insert(at, kPieces[random() % std::size(kPieces)]);
                    break;
                default:
                    data[at] = static_cast<char>(random() & 0xFFU);
            }
        }
        try {
            crypt::Header(data).scrypt();
        } catch (const crypt::Error&) {  // that is the expected answer
        }
    }
    CHECK(true);
}
