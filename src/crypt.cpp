#include "crypt.h"

#include <sodium.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <fstream>
#include <mutex>
#include <new>
#include <utility>

#include "i18n.h"
#include "unicode.h"

namespace ded::crypt {
namespace {

constexpr ByteView kMagic = "age-encryption.org/";
constexpr ByteView kVersion1 = "age-encryption.org/v1\n";
constexpr ByteView kArmorBegin = "-----BEGIN AGE ENCRYPTED FILE-----";
constexpr ByteView kArmorEnd = "-----END AGE ENCRYPTED FILE-----";
constexpr ByteView kSaltLabel = "age-encryption.org/v1/scrypt";
constexpr size_t kTag = crypto_aead_chacha20poly1305_ietf_ABYTES;
constexpr size_t kKeySize = crypto_aead_chacha20poly1305_ietf_KEYBYTES;
constexpr size_t kNonceSize = crypto_aead_chacha20poly1305_ietf_NPUBBYTES;
constexpr size_t kFileKeySize = 16;
constexpr size_t kSaltSize = 16;
constexpr size_t kArmorLine = 64;
constexpr uint32_t kScryptBlock = 8;

std::atomic<int> g_default_work{kDefaultWork};
std::function<void(Bytes&)> g_payload_hook;  // NOLINT: only tests set it

void init_library() {
    static const bool ready = sodium_init() >= 0;
    if (!ready) {
        throw std::runtime_error("libsodium cannot start");
    }
}

// libsodium wants a valid address even for empty data.
const unsigned char* raw(ByteView bytes) {
    return reinterpret_cast<const unsigned char*>(bytes.data() != nullptr ? bytes.data() : "");
}
unsigned char* raw(Bytes& bytes) {
    return reinterpret_cast<unsigned char*>(bytes.data());
}

[[noreturn]] void bad_format() {
    throw Error(Problem::format, tr("The header of the encrypted file is damaged."));
}

Bytes random_bytes(size_t size) {
    Bytes out(size, '\0');
    randombytes_buf(out.data(), out.size());
    return out;
}

// ---------------------------------------------------------------- text parts of the format
Bytes to_base64(ByteView data, int variant) {
    Bytes out(sodium_base64_encoded_len(data.size(), variant), '\0');
    sodium_bin2base64(out.data(), out.size(), raw(data), data.size(), variant);
    out.pop_back();  // the zero at the end
    return out;
}

// Strict: only what to_base64() would have written.
Bytes from_base64(ByteView text, int variant) {
    Bytes out(text.size() / 4 * 3 + 3, '\0');
    size_t length = 0;
    const char* end = nullptr;
    const int result =
        sodium_base642bin(raw(out), out.size(), text.data(), text.size(), nullptr, &length, &end, variant);
    if (result != 0 || end != text.data() + text.size()) {
        bad_format();
    }
    out.resize(length);
    if (to_base64(out, variant) != text) {
        bad_format();
    }
    return out;
}

Bytes encode_part(ByteView data) {
    return to_base64(data, sodium_base64_VARIANT_ORIGINAL_NO_PADDING);
}
Bytes decode_part(ByteView text) {
    return from_base64(text, sodium_base64_VARIANT_ORIGINAL_NO_PADDING);
}

Bytes armor(ByteView data) {
    const Bytes text = to_base64(data, sodium_base64_VARIANT_ORIGINAL);
    Bytes out(kArmorBegin);
    out.reserve(text.size() + text.size() / kArmorLine + 100);
    for (size_t i = 0; i < text.size(); i += kArmorLine) {
        out.push_back('\n');
        out.append(text, i, kArmorLine);
    }
    out.push_back('\n');
    out += kArmorEnd;
    out.push_back('\n');
    return out;
}

Bytes dearmor(ByteView data) {
    const size_t first = data.find_first_not_of(" \t\r\n");
    if (first == ByteView::npos) {
        bad_format();
    }
    data = data.substr(first, data.find_last_not_of(" \t\r\n") - first + 1);

    std::vector<ByteView> lines;
    while (true) {
        const size_t end = data.find('\n');
        ByteView line = data.substr(0, end);
        if (end != ByteView::npos && line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        lines.push_back(line);
        if (end == ByteView::npos) {
            break;
        }
        data.remove_prefix(end + 1);
    }
    if (lines.size() < 3 || lines.front() != kArmorBegin || lines.back() != kArmorEnd) {
        bad_format();
    }
    Bytes text;
    for (size_t i = 1; i + 1 < lines.size(); ++i) {
        const bool last = i + 2 == lines.size();
        if (lines[i].size() > kArmorLine || lines[i].empty() || (!last && lines[i].size() != kArmorLine)) {
            bad_format();
        }
        text += lines[i];
    }
    return from_base64(text, sodium_base64_VARIANT_ORIGINAL);
}

bool is_visible(ByteView text) {
    return !text.empty() &&
           std::all_of(text.begin(), text.end(), [](char c) { return c >= '!' && c <= '~'; });
}

// ---------------------------------------------------------------- keys
Secret hmac(ByteView key, std::initializer_list<ByteView> parts) {
    crypto_auth_hmacsha256_state state;
    crypto_auth_hmacsha256_init(&state, raw(key), key.size());
    for (const ByteView part : parts) {
        crypto_auth_hmacsha256_update(&state, raw(part), part.size());
    }
    Secret out(crypto_auth_hmacsha256_BYTES);
    crypto_auth_hmacsha256_final(&state, out.data());
    sodium_memzero(&state, sizeof state);
    return out;
}

ByteView view(const Secret& secret) {
    return {reinterpret_cast<const char*>(secret.data()), secret.size()};
}

// HKDF-SHA-256 with a result of 32 bytes.
Secret hkdf(const Secret& key, ByteView salt, ByteView info) {
    return hmac(view(hmac(salt, {view(key)})), {info, ByteView("\x01", 1)});
}

Secret header_mac(const Secret& file_key, ByteView signed_part) {
    return hmac(view(hkdf(file_key, {}, "header")), {signed_part});
}

// The key that protects the key of the file.
Secret wrap_key(const Secret& password, ByteView salt, int work) {
    // One at a time: every call takes up to a few hundred megabytes
    static std::mutex one;
    const std::lock_guard guard(one);
    init_library();
    const Bytes full_salt = Bytes(kSaltLabel) + Bytes(salt);
    Secret key(kKeySize);
    if (crypto_pwhash_scryptsalsa208sha256_ll(password.data(), password.size(), raw(full_salt),
                                              full_salt.size(), uint64_t{1} << static_cast<unsigned>(work),
                                              kScryptBlock, 1, key.data(), key.size()) != 0) {
        throw Error(Problem::memory, tr("Not enough memory to check the password."));
    }
    return key;
}

// The spellings of a password to try. Accented letters can be typed as one or two characters:
// ded writes files with the first form and tries the second one when opening.
std::vector<Secret> spellings(ByteView password) {
    Bytes composed = unicode::nfc(password);
    std::vector<Secret> out;
    out.emplace_back(ByteView(composed));
    if (composed != password) {
        out.emplace_back(password);
    }
    sodium_memzero(composed.data(), composed.size());
    return out;
}

// ---------------------------------------------------------------- pieces of the text
using Nonce = std::array<unsigned char, kNonceSize>;

Nonce nonce_of(uint64_t index, bool last) {
    Nonce nonce{};
    for (size_t i = 0; i < 8; ++i) {
        nonce.at(kNonceSize - 2 - i) = static_cast<unsigned char>((index >> (8 * i)) & 0xFFU);
    }
    nonce.back() = last ? 1 : 0;
    return nonce;
}

void encrypt_to(Bytes& out, const Secret& key, const Nonce& nonce, ByteView plain) {
    const size_t start = out.size();
    out.resize(start + plain.size() + kTag);
    crypto_aead_chacha20poly1305_ietf_encrypt(raw(out) + start, nullptr, raw(plain), plain.size(), nullptr, 0,
                                              nullptr, nonce.data(), key.data());
}

// Append the decrypted piece; false if it is damaged, and then nothing is appended.
bool decrypt_to(Bytes& out, const Secret& key, const Nonce& nonce, ByteView piece) {
    if (piece.size() < kTag) {
        return false;
    }
    const size_t start = out.size();
    out.resize(start + piece.size() - kTag);
    // libsodium wants a valid address even for an empty result
    unsigned char nothing = 0;
    unsigned char* target = piece.size() > kTag ? raw(out) + start : &nothing;
    if (crypto_aead_chacha20poly1305_ietf_decrypt(target, nullptr, nullptr, raw(piece), piece.size(), nullptr,
                                                  0, nonce.data(), key.data()) != 0) {
        out.resize(start);
        return false;
    }
    return true;
}

std::string about(bool armored, int work) {
    return std::string("age v1") + (armored ? ", armor" : "") + ", scrypt 2^" + std::to_string(work) + " (" +
           std::to_string((uint64_t{1} << static_cast<unsigned>(work)) >> 10U) + " MB)";
}

std::string damaged_text(size_t size) {
    return unicode::to_utf8(
        say("The file is damaged or cut off. Undamaged text at its start: %d bytes.", size));
}

}  // namespace

const char* to_string(Problem problem) {
    switch (problem) {
        case Problem::memory:
            return "memory";
        case Problem::format:
            return "format";
        case Problem::version:
            return "version";
        case Problem::recipient:
            return "recipient";
        case Problem::work:
            return "work";
        case Problem::password:
            return "password";
        case Problem::damaged:
            return "damaged";
    }
    return "";
}

Damaged::Damaged(Bytes start)
    : Error(Problem::damaged, damaged_text(start.size())), plain(std::move(start)) {}

// ---------------------------------------------------------------- Secret
void Secret::wipe() noexcept {
    if (!data_.empty()) {
        sodium_memzero(data_.data(), data_.size());
    }
}

Secret& Secret::operator=(const Secret& other) {
    if (this != &other) {
        std::vector<unsigned char> copy = other.data_;
        wipe();
        data_ = std::move(copy);
    }
    return *this;
}

Secret& Secret::operator=(Secret&& other) noexcept {
    if (this != &other) {
        wipe();
        data_ = std::move(other.data_);
    }
    return *this;
}

// ---------------------------------------------------------------- the header
bool is_encrypted(ByteView data) {
    if (data.starts_with(kMagic)) {
        const ByteView start = data.substr(0, 200);
        const size_t end = start.find('\n');
        const ByteView version = start.substr(0, end).substr(kMagic.size());
        if (version == "v1") {
            return end != ByteView::npos && start.substr(end + 1).starts_with("->");
        }
        return version.size() >= 2 && version[0] == 'v' && version[1] >= '0' && version[1] <= '9' &&
               is_visible(version);  // a later version
    }
    const ByteView start = data.substr(0, 4096);
    const size_t first = start.find_first_not_of(" \t\n\r\v\f");
    return first != ByteView::npos && start.substr(first).starts_with(kArmorBegin);
}

bool is_encrypted_file(const std::filesystem::path& file) {
    Bytes start(4096, '\0');
    std::ifstream stream(file, std::ios::binary);
    stream.read(start.data(), std::ssize(start));
    return is_encrypted(ByteView(start).substr(0, static_cast<size_t>(stream.gcount())));
}

Header::Header(ByteView data) : armored_(!data.starts_with(kMagic)) {
    init_library();
    data_ = armored_ ? dearmor(data) : Bytes(data);
    if (!data_.starts_with(kVersion1)) {
        if (data_.starts_with(kMagic)) {
            throw Error(Problem::version, tr("The file is encrypted in a newer version of the age format. "
                                             "Update ded and try again."));
        }
        bad_format();
    }
    // The line that starts at pos; moves pos to the next one
    size_t pos = kVersion1.size();
    const auto next_line = [&]() -> ByteView {
        const size_t end = data_.find('\n', pos);
        if (end == Bytes::npos) {
            bad_format();
        }
        const ByteView line = ByteView(data_).substr(pos, end - pos);
        pos = end + 1;
        return line;
    };
    while (true) {
        const size_t start = pos;
        const ByteView line = next_line();
        if (line.starts_with("---")) {
            if (stanzas_.empty() || !line.starts_with("--- ") || line.size() != 47) {
                bad_format();
            }
            mac_ = decode_part(line.substr(4));
            signed_ = start + 3;
            payload_ = pos;
            return;
        }
        Stanza stanza;
        ByteView rest = line;
        bool marker = true;
        while (true) {
            const size_t space = rest.find(' ');
            const ByteView word = rest.substr(0, space);
            if (!is_visible(word) || (marker && word != "->")) {
                bad_format();
            }
            if (!std::exchange(marker, false)) {
                stanza.arguments.emplace_back(word);
            }
            if (space == ByteView::npos) {
                break;
            }
            rest.remove_prefix(space + 1);
        }
        if (stanza.arguments.empty()) {
            bad_format();
        }
        Bytes body;
        while (true) {
            const ByteView part = next_line();
            if (part.size() > 64) {
                bad_format();
            }
            body += part;
            if (part.size() < 64) {
                break;
            }
        }
        stanza.body = decode_part(body);
        stanzas_.push_back(std::move(stanza));
    }
}

Header::Scrypt Header::scrypt() const {
    const auto mine = std::find_if(stanzas_.begin(), stanzas_.end(),
                                   [](const Stanza& stanza) { return stanza.arguments[0] == "scrypt"; });
    if (mine == stanzas_.end()) {
        throw Error(Problem::recipient, tr("The file is encrypted for a key, not with a password. "
                                           "ded cannot open it, use the age program."));
    }
    if (stanzas_.size() != 1 || mine->arguments.size() != 3) {
        bad_format();
    }
    const Bytes& number = mine->arguments[2];
    if (number[0] == '0' ||
        !std::all_of(number.begin(), number.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        bad_format();
    }
    Bytes salt = decode_part(mine->arguments[1]);
    if (salt.size() != kSaltSize || mine->body.size() != kFileKeySize + kTag) {
        bad_format();
    }
    const int work = number.size() > 2 ? kMaxWork + 1 : std::stoi(number);
    if (work > kMaxWork) {
        throw Error(Problem::work, tr("The file asks for too much memory to check the password."));
    }
    return {std::move(salt), work, mine->body};
}

void Header::verify(const Secret& file_key) const {
    const Secret expected = header_mac(file_key, signed_part());
    if (mac_.size() != expected.size() || sodium_memcmp(mac_.data(), expected.data(), mac_.size()) != 0) {
        bad_format();
    }
}

// ---------------------------------------------------------------- the text
Bytes seal_payload(const Secret& file_key, ByteView plain) {
    init_library();
    Bytes out = random_bytes(kSaltSize);
    const Secret key = hkdf(file_key, out, "payload");
    const size_t count = std::max<size_t>(1, (plain.size() + kChunk - 1) / kChunk);
    out.reserve(kSaltSize + plain.size() + count * kTag);
    for (size_t i = 0; i < count; ++i) {
        encrypt_to(out, key, nonce_of(i, i == count - 1), plain.substr(i * kChunk, kChunk));
    }
    return out;
}

Bytes open_payload(const Secret& file_key, ByteView payload) {
    init_library();
    if (payload.size() <= kSaltSize) {
        throw Damaged({});
    }
    const Secret key = hkdf(file_key, payload.substr(0, kSaltSize), "payload");
    payload.remove_prefix(kSaltSize);
    const size_t size = kChunk + kTag;
    const size_t count = (payload.size() + size - 1) / size;
    Bytes out;
    out.reserve(payload.size());
    for (size_t i = 0; i < count; ++i) {
        const ByteView piece = payload.substr(i * size, size);
        const bool at_end = i == count - 1;
        const size_t before = out.size();
        const bool as_expected = decrypt_to(out, key, nonce_of(i, at_end), piece);
        // The other mark means that the end is missing, or something was added after it
        const bool readable = as_expected || decrypt_to(out, key, nonce_of(i, !at_end), piece);
        // Only a text without a single character may have an empty last piece
        const bool empty = i > 0 && out.size() == before;
        if (!readable || empty || !as_expected) {
            throw Damaged(std::move(out));
        }
    }
    return out;
}

// ---------------------------------------------------------------- the password
Lock::Lock(ByteView password, Options options)
    : password_(std::move(spellings(password).front())),
      work_(std::max(options.work, g_default_work.load())),
      armored_(options.armored) {}

Lock::Lock(Proved /*tag*/, Secret password, Options options)
    : password_(std::move(password)),
      work_(std::max(options.work, g_default_work.load())),
      armored_(options.armored),
      proved_(true) {}

Lock::Prepared Lock::make_header(const Secret& password, int work) {
    init_library();
    const Bytes salt = random_bytes(kSaltSize);
    Secret file_key(kFileKeySize);
    randombytes_buf(file_key.data(), file_key.size());
    Bytes wrapped;
    encrypt_to(wrapped, wrap_key(password, salt, work), Nonce{}, view(file_key));
    Bytes header(kVersion1);
    header +=
        "-> scrypt " + encode_part(salt) + " " + std::to_string(work) + "\n" + encode_part(wrapped) + "\n---";
    const Secret mac = header_mac(file_key, header);
    header += " " + encode_part(view(mac)) + "\n";
    return {std::move(header), std::move(file_key)};
}

void Lock::prepare() {
    if (next_.valid()) {
        return;
    }
    try {
        next_ = std::async(std::launch::async, &Lock::make_header, password_, work_);
    } catch (const std::system_error&) {  // no thread to be had: saving will do the work itself
    }
}

Lock::Prepared Lock::take() {
    if (next_.valid()) {
        try {
            return next_.get();
        } catch (const std::exception&) {  // try once more; a second failure is reported
        }
    }
    return make_header(password_, work_);
}

Bytes Lock::write(const Prepared& made, ByteView plain) {
    Bytes payload = seal_payload(made.file_key, plain);
    if (g_payload_hook) {
        g_payload_hook(payload);
    }
    // Memory and processors fail too: read it back before the old file is replaced
    bool same = false;
    try {
        same = open_payload(made.file_key, payload) == plain;
    } catch (const Damaged&) {
        same = false;
    }
    Bytes data = made.header + payload;
    if (same && !proved_) {
        try {
            same = unlock(data, *this).plain == plain;
        } catch (const Error& error) {
            if (error.problem == Problem::memory) {
                throw;
            }
            same = false;
        }
        proved_ = same;
    }
    if (!same) {
        throw Error(Problem::damaged,
                    tr("The encrypted text could not be read back, the file was not written."));
    }
    return armored_ ? armor(data) : data;
}

Bytes Lock::seal(ByteView plain) {
    Bytes data = write(take(), plain);
    prepare();
    return data;
}

Bytes Lock::seal_copy(ByteView plain) {
    if (!copy_) {
        copy_ = take();
        prepare();
    }
    return write(*copy_, plain);
}

std::string Lock::about() const {
    return crypt::about(armored_, work_);
}

Unlocked unlock_with(ByteView data, const std::vector<Secret>& passwords) {
    const Header header(data);
    const Header::Scrypt scrypt = header.scrypt();
    for (const Secret& password : passwords) {
        Bytes opened;
        opened.reserve(kFileKeySize);
        if (!decrypt_to(opened, wrap_key(password, scrypt.salt, scrypt.work), Nonce{}, scrypt.wrapped_key)) {
            continue;
        }
        const Secret file_key{ByteView(opened)};
        sodium_memzero(opened.data(), opened.size());
        header.verify(file_key);
        std::shared_ptr<Lock> lock(
            new Lock(Lock::Proved{}, password, {.work = scrypt.work, .armored = header.armored()}));
        try {
            return {open_payload(file_key, header.payload()), std::move(lock)};
        } catch (Damaged& damaged) {
            damaged.lock = std::move(lock);
            throw;
        }
    }
    throw Error(Problem::password, tr("Wrong password."));
}

Unlocked unlock(ByteView data, ByteView password) {
    return unlock_with(data, spellings(password));
}

Unlocked unlock(ByteView data, const Lock& lock) {
    return unlock_with(data, {lock.password_});
}

std::string describe(ByteView data) {
    const Header header(data);
    return about(header.armored(), header.scrypt().work);
}

std::string library_version() {
    return std::string("libsodium ") + sodium_version_string();
}

namespace testing {
void set_default_work(int work) {
    g_default_work = work == 0 ? kDefaultWork : work;
}
void set_payload_hook(std::function<void(Bytes&)> hook) {
    g_payload_hook = std::move(hook);
}
}  // namespace testing

}  // namespace ded::crypt
