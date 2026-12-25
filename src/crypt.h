// Files protected by a password, in the open age format (https://age-encryption.org/v1).
//
// Only the part of the format that works with passwords is here: ded opens what "age -p" and
// "rage -p" write, and they open what ded writes. The algorithms come from libsodium.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "bytes.h"

namespace ded::crypt {

inline constexpr size_t kChunk = size_t{64} * 1024;
// How hard it is to try one password: 2**work steps of scrypt, 256 MB of memory. It is written in
// every file, so it can be raised later: older files still open and get the new value when saved.
inline constexpr int kDefaultWork = 18;
inline constexpr int kMaxWork = 22;  // the limit of the age program; a file cannot ask for more

enum class Problem { memory, format, version, recipient, work, password, damaged };

const char* to_string(Problem problem);  // the word printed by "ded --check"

class Error : public std::runtime_error {
  public:
    Error(Problem kind, const std::string& text) : std::runtime_error(text), problem(kind) {}
    Problem problem;
};

class Lock;

// The password is right, but a part of the text is damaged or missing.
class Damaged : public Error {
  public:
    explicit Damaged(Bytes start);
    Bytes plain;                 // what comes before the damage
    std::shared_ptr<Lock> lock;  // to save that text with the same password
};

// Bytes that are erased from memory when they are not needed any more.
class Secret {
  public:
    Secret() = default;
    explicit Secret(size_t size) : data_(size) {}
    explicit Secret(ByteView bytes) : data_(bytes.begin(), bytes.end()) {}
    Secret(const Secret&) = default;
    Secret(Secret&& other) noexcept : data_(std::move(other.data_)) {}
    Secret& operator=(const Secret& other);
    Secret& operator=(Secret&& other) noexcept;
    ~Secret() { wipe(); }

    unsigned char* data() { return data_.data(); }
    // Never null: libsodium wants a valid address even for an empty password
    const unsigned char* data() const {
        static constexpr unsigned char kNothing = 0;
        return data_.empty() ? &kNothing : data_.data();
    }
    size_t size() const { return data_.size(); }

  private:
    void wipe() noexcept;
    std::vector<unsigned char> data_;
};

// Does the data start like an age file? A text that only mentions age does not.
bool is_encrypted(ByteView data);
bool is_encrypted_file(const std::filesystem::path& file);  // also false if it cannot be read

// The readable start of a file: who can open it and how. Throws Error.
class Header {
  public:
    explicit Header(ByteView data);

    struct Scrypt {
        Bytes salt;
        int work;
        Bytes wrapped_key;
    };
    // Of a file protected by a password; throws Error for other files.
    Scrypt scrypt() const;
    // Is it the header that was written with this key? Throws Error if not.
    void verify(const Secret& file_key) const;

    bool armored() const { return armored_; }
    ByteView signed_part() const { return ByteView(data_).substr(0, signed_); }
    ByteView payload() const { return ByteView(data_).substr(payload_); }

  private:
    struct Stanza {
        std::vector<Bytes> arguments;
        Bytes body;
    };
    Bytes data_;  // the file without the armor
    bool armored_ = false;
    std::vector<Stanza> stanzas_;
    Bytes mac_;
    size_t signed_ = 0;
    size_t payload_ = 0;
};

// The encrypted text after the header. Every piece of 64 KB is checked; open_payload() throws
// Damaged with the text before the damage.
Bytes seal_payload(const Secret& file_key, ByteView plain);
Bytes open_payload(const Secret& file_key, ByteView payload);

// The password of an open file.
//
// The format wants a new salt and a new key each time a file is written, and working them out takes
// about half a second on purpose. So the next header is prepared in the background, and saving does
// not have to wait for it. One thread at a time may use a Lock.
class Lock {
  public:
    struct Options {
        int work = 0;  // at least this, if it is above the default
        bool armored = false;
    };
    // password: UTF-8 as typed. Accented letters are stored in their composed form.
    explicit Lock(ByteView password, Options options);
    explicit Lock(ByteView password) : Lock(password, Options{}) {}
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
    ~Lock() = default;

    // Bytes of a file to be saved. The result was decrypted and compared with the text.
    Bytes seal(ByteView plain);
    // Bytes of the recovery copy. It is rewritten every few seconds, so it keeps its key while the
    // file is open; the format changes the rest of the encryption each time.
    Bytes seal_copy(ByteView plain);

    // Work out the next header in the background.
    void prepare();

    int work() const { return work_; }
    bool armored() const { return armored_; }
    std::string about() const;

  private:
    friend struct Unlocked unlock(ByteView data, ByteView password);
    friend struct Unlocked unlock(ByteView data, const Lock& lock);
    friend struct Unlocked unlock_with(ByteView data, const std::vector<Secret>& passwords);
    struct Prepared {
        Bytes header;
        Secret file_key;
    };
    struct Proved {};
    Lock(Proved, Secret password, Options options);

    static Prepared make_header(const Secret& password, int work);
    Prepared take();
    Bytes write(const Prepared& made, ByteView plain);

    Secret password_;
    int work_;
    bool armored_;
    bool proved_ = false;  // a file was opened with this password
    std::future<Prepared> next_;
    std::optional<Prepared> copy_;
};

struct Unlocked {
    Bytes plain;
    std::shared_ptr<Lock> lock;
};

// Decrypt. Throws Error; the problem "password" means: ask again.
Unlocked unlock(ByteView data, ByteView password);
// With the password of another file.
Unlocked unlock(ByteView data, const Lock& lock);

// What can be said about an encrypted file without the password.
std::string describe(ByteView data);

std::string library_version();

namespace testing {
// Use cheap passwords in tests. 0: back to the default.
void set_default_work(int work);
// Called with every encrypted payload before it is read back, to imitate failing memory.
void set_payload_hook(std::function<void(Bytes&)> hook);
}  // namespace testing

}  // namespace ded::crypt
