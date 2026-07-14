#include "AkiCore.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>

namespace aki {
namespace {

constexpr std::array<uint8_t, 4> kZ64Magic{0x80, 0x37, 0x12, 0x40};
constexpr std::array<uint8_t, 4> kV64Magic{0x37, 0x80, 0x40, 0x12};
constexpr std::array<uint8_t, 4> kN64Magic{0x40, 0x12, 0x37, 0x80};
constexpr char kPtrTablesMagic[] = "N64 PtrTablesV2";

uint16_t ReadBe16(const std::vector<uint8_t>& data, size_t offset) {
    if (offset + 2 > data.size()) throw std::out_of_range("ReadBe16");
    return static_cast<uint16_t>((data[offset] << 8) | data[offset + 1]);
}

int16_t ReadBeS16(const std::vector<uint8_t>& data, size_t offset) {
    return static_cast<int16_t>(ReadBe16(data, offset));
}

uint32_t ReadBe32(const std::vector<uint8_t>& data, size_t offset) {
    if (offset + 4 > data.size()) throw std::out_of_range("ReadBe32");
    return (static_cast<uint32_t>(data[offset]) << 24) |
           (static_cast<uint32_t>(data[offset + 1]) << 16) |
           (static_cast<uint32_t>(data[offset + 2]) << 8) |
           static_cast<uint32_t>(data[offset + 3]);
}

uint16_t ReadLe16(const std::vector<uint8_t>& data, size_t offset) {
    if (offset + 2 > data.size()) throw std::out_of_range("ReadLe16");
    return static_cast<uint16_t>(data[offset] |
                                 (static_cast<uint16_t>(data[offset + 1]) << 8));
}

uint32_t ReadLe32(const std::vector<uint8_t>& data, size_t offset) {
    if (offset + 4 > data.size()) throw std::out_of_range("ReadLe32");
    return static_cast<uint32_t>(data[offset]) |
           (static_cast<uint32_t>(data[offset + 1]) << 8) |
           (static_cast<uint32_t>(data[offset + 2]) << 16) |
           (static_cast<uint32_t>(data[offset + 3]) << 24);
}

void WriteBe32(std::vector<uint8_t>& data, size_t offset, uint32_t value) {
    if (offset + 4 > data.size()) throw std::out_of_range("WriteBe32");
    data[offset] = static_cast<uint8_t>((value >> 24) & 0xFF);
    data[offset + 1] = static_cast<uint8_t>((value >> 16) & 0xFF);
    data[offset + 2] = static_cast<uint8_t>((value >> 8) & 0xFF);
    data[offset + 3] = static_cast<uint8_t>(value & 0xFF);
}

uint32_t RotateLeft32(uint32_t value, uint32_t amount) {
    amount &= 31U;
    if (amount == 0) return value;
    return (value << amount) | (value >> (32U - amount));
}

void WriteLe16(std::ostream& out, uint16_t value) {
    const char bytes[2]{
        static_cast<char>(value & 0xFF),
        static_cast<char>((value >> 8) & 0xFF),
    };
    out.write(bytes, 2);
}

void WriteLe32(std::ostream& out, uint32_t value) {
    const char bytes[4]{
        static_cast<char>(value & 0xFF),
        static_cast<char>((value >> 8) & 0xFF),
        static_cast<char>((value >> 16) & 0xFF),
        static_cast<char>((value >> 24) & 0xFF),
    };
    out.write(bytes, 4);
}

std::string Trim(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

std::vector<std::string> ParseCsvLine(const std::string& line) {
    std::vector<std::string> fields;
    std::string current;
    bool quoted = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];
        if (quoted) {
            if (ch == '"') {
                if (i + 1 < line.size() && line[i + 1] == '"') {
                    current.push_back('"');
                    ++i;
                } else {
                    quoted = false;
                }
            } else {
                current.push_back(ch);
            }
        } else if (ch == '"') {
            quoted = true;
        } else if (ch == ',') {
            fields.push_back(current);
            current.clear();
        } else {
            current.push_back(ch);
        }
    }
    fields.push_back(current);
    return fields;
}

std::string CsvEscape(const std::string& value) {
    if (value.find_first_of(",\"\r\n") == std::string::npos) return value;
    std::string escaped = "\"";
    for (char ch : value) {
        if (ch == '"') escaped += "\"\"";
        else escaped += ch;
    }
    escaped += '"';
    return escaped;
}

uint32_t ParseHex(const std::string& value) {
    return static_cast<uint32_t>(std::stoul(value, nullptr, 16));
}

std::string CleanAscii(const uint8_t* bytes, size_t length) {
    std::string value;
    value.reserve(length);
    for (size_t i = 0; i < length; ++i) {
        const uint8_t ch = bytes[i];
        value.push_back((ch >= 0x20 && ch <= 0x7E) ? static_cast<char>(ch) : ' ');
    }
    return Trim(value);
}

class Sha1 {
public:
    Sha1() { reset(); }

    void update(const uint8_t* data, size_t length) {
        for (size_t i = 0; i < length; ++i) {
            buffer_[bufferSize_++] = data[i];
            totalBits_ += 8;
            if (bufferSize_ == 64) {
                processBlock(buffer_.data());
                bufferSize_ = 0;
            }
        }
    }

    std::string finish() {
        buffer_[bufferSize_++] = 0x80;
        if (bufferSize_ > 56) {
            while (bufferSize_ < 64) buffer_[bufferSize_++] = 0;
            processBlock(buffer_.data());
            bufferSize_ = 0;
        }
        while (bufferSize_ < 56) buffer_[bufferSize_++] = 0;
        for (int shift = 56; shift >= 0; shift -= 8) {
            buffer_[bufferSize_++] = static_cast<uint8_t>((totalBits_ >> shift) & 0xFF);
        }
        processBlock(buffer_.data());

        std::ostringstream out;
        out << std::hex << std::setfill('0');
        for (uint32_t value : state_) out << std::setw(8) << value;
        return out.str();
    }

private:
    std::array<uint32_t, 5> state_{};
    std::array<uint8_t, 64> buffer_{};
    size_t bufferSize_ = 0;
    uint64_t totalBits_ = 0;

    static uint32_t Rol(uint32_t value, unsigned bits) {
        return (value << bits) | (value >> (32 - bits));
    }

    void reset() {
        state_ = {0x67452301U, 0xEFCDAB89U, 0x98BADCFEU, 0x10325476U, 0xC3D2E1F0U};
        bufferSize_ = 0;
        totalBits_ = 0;
    }

    void processBlock(const uint8_t* block) {
        uint32_t words[80]{};
        for (int i = 0; i < 16; ++i) {
            words[i] = (static_cast<uint32_t>(block[i * 4]) << 24) |
                       (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
                       (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
                       static_cast<uint32_t>(block[i * 4 + 3]);
        }
        for (int i = 16; i < 80; ++i) {
            words[i] = Rol(words[i - 3] ^ words[i - 8] ^ words[i - 14] ^ words[i - 16], 1);
        }

        uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3], e = state_[4];
        for (int i = 0; i < 80; ++i) {
            uint32_t f = 0;
            uint32_t k = 0;
            if (i < 20) {
                f = (b & c) | ((~b) & d);
                k = 0x5A827999U;
            } else if (i < 40) {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1U;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDCU;
            } else {
                f = b ^ c ^ d;
                k = 0xCA62C1D6U;
            }
            const uint32_t temp = Rol(a, 5) + f + e + k + words[i];
            e = d;
            d = c;
            c = Rol(b, 30);
            b = a;
            a = temp;
        }
        state_[0] += a;
        state_[1] += b;
        state_[2] += c;
        state_[3] += d;
        state_[4] += e;
    }
};

std::string Sha1Hex(const std::vector<uint8_t>& data) {
    Sha1 sha;
    sha.update(data.data(), data.size());
    return sha.finish();
}

bool HasMagic(const std::vector<uint8_t>& data, uint32_t offset, const char* magic, size_t length) {
    return offset + length <= data.size() && std::memcmp(data.data() + offset, magic, length) == 0;
}

int16_t Clamp16(int32_t value) {
    if (value > std::numeric_limits<int16_t>::max()) return std::numeric_limits<int16_t>::max();
    if (value < std::numeric_limits<int16_t>::min()) return std::numeric_limits<int16_t>::min();
    return static_cast<int16_t>(value);
}

void AddAlternateUnique(RateInfo& info, uint32_t rate) {
    if (info.primaryHz && *info.primaryHz == rate) return;
    if (std::find(info.alternateHz.begin(), info.alternateHz.end(), rate) == info.alternateHz.end()) {
        info.alternateHz.push_back(rate);
    }
}


std::map<uint16_t, std::vector<uint8_t>> TraceAkiBankPitchKeys(
    const LoadedRom& rom,
    const BankDefinition& bank,
    uint32_t bankSoundCount) {
    std::map<uint16_t, std::vector<uint8_t>> result;
    const uint32_t objectOffset = bank.sequenceObjectOffset;
    if (objectOffset == 0 || rom.z64.size() < objectOffset + 0x20) return result;

    try {
        const uint32_t wrapperCount = ReadBe32(rom.z64, objectOffset);
        const uint32_t selectorCount = ReadBe32(rom.z64, objectOffset + 8);
        const uint32_t selectorMapRelative = ReadBe32(rom.z64, objectOffset + 0x14);
        if (wrapperCount == 0 || wrapperCount > 0x1000) return result;
        if (selectorCount == 0 || selectorCount > bankSoundCount) return result;
        if (selectorMapRelative < 0x20 ||
            static_cast<uint64_t>(objectOffset) + selectorMapRelative +
                    static_cast<uint64_t>(selectorCount) * 2 >
                rom.z64.size()) {
            return result;
        }

        std::vector<uint16_t> selectorToWave(selectorCount);
        for (uint32_t i = 0; i < selectorCount; ++i) {
            selectorToWave[i] =
                ReadBe16(rom.z64, objectOffset + selectorMapRelative + i * 2);
            if (selectorToWave[i] >= bankSoundCount) return {};
        }

        std::vector<uint32_t> starts(wrapperCount);
        for (uint32_t i = 0; i < wrapperCount; ++i) {
            const size_t entry = objectOffset + 0x18 + i * 8;
            if (entry + 8 > rom.z64.size()) return {};
            starts[i] = ReadBe32(rom.z64, entry);
        }

        const std::map<uint8_t, int> fixedLengths{
            {0x82,1},{0x83,0},{0x84,7},{0x85,1},{0x86,2},{0x87,1},
            {0x88,3},{0x89,3},{0x8A,0},{0x8C,0},{0x8D,1},{0x8E,0},
            {0x8F,1},{0x91,0},{0x92,0},{0x93,0},{0x94,0},{0x95,1},
            {0x96,0},{0x97,3},{0x98,0},{0x99,0},{0x9A,0},{0x9B,1},
            {0x9C,1},{0x9D,2},{0x9F,0},{0xA0,1},{0xA1,6},{0xA2,1},
            {0xA3,2},{0xA4,2},{0xA5,2},{0xA6,1},{0xA8,1},{0xA9,1},
            {0xAA,1},{0xAC,0},
        };
        const std::set<uint8_t> variableOps{0x81,0x8B,0x90,0x9E,0xA7};

        for (uint32_t wrapper = 0; wrapper < wrapperCount; ++wrapper) {
            const uint32_t startRelative = starts[wrapper];
            const uint32_t endRelative =
                (wrapper + 1 < wrapperCount) ? starts[wrapper + 1] : selectorMapRelative;
            if (startRelative >= endRelative ||
                static_cast<uint64_t>(objectOffset) + endRelative > rom.z64.size()) {
                continue;
            }

            size_t pos = objectOffset + startRelative;
            const size_t end = objectOffset + endRelative;
            std::optional<uint32_t> selector;

            while (pos < end) {
                const uint8_t value = rom.z64[pos++];
                if (value >= 0x80) {
                    const uint8_t opcode = value;
                    if (opcode == 0x80) break;

                    size_t parameterLength = 0;
                    if (variableOps.count(opcode)) {
                        if (pos >= end) break;
                        parameterLength = (rom.z64[pos] & 0x80) ? 2 : 1;
                    } else if (opcode == 0xAB) {
                        if (pos >= end) break;
                        parameterLength = 1;
                        if (pos + 1 < end) {
                            parameterLength += (rom.z64[pos + 1] & 0x80) ? 2 : 1;
                        }
                    } else {
                        const auto it = fixedLengths.find(opcode);
                        if (it == fixedLengths.end()) break;
                        parameterLength = static_cast<size_t>(it->second);
                    }

                    if (pos + parameterLength > end) break;
                    if (opcode == 0x81 && parameterLength > 0) {
                        if ((rom.z64[pos] & 0x80) && parameterLength >= 2) {
                            selector = ((rom.z64[pos] & 0x7F) << 8) |
                                       rom.z64[pos + 1];
                        } else {
                            selector = rom.z64[pos];
                        }
                    }
                    pos += parameterLength;
                    continue;
                }

                const uint8_t pitchKey = value;
                if (pos >= end) break;
                const size_t durationLength = (rom.z64[pos] & 0x80) ? 2 : 1;
                if (pos + durationLength > end) break;
                pos += durationLength;

                if (!selector || *selector >= selectorToWave.size()) continue;
                const uint16_t waveId = selectorToWave[*selector];
                auto& keys = result[waveId];
                if (std::find(keys.begin(), keys.end(), pitchKey) == keys.end()) {
                    keys.push_back(pitchKey);
                }
            }
        }
    } catch (...) {
        result.clear();
    }
    return result;
}

uint32_t AkiPlaybackRateFromPitch(uint32_t mixerRateHz,
                                  uint8_t pitchKey,
                                  int16_t coarseTuneSemitones) {
    if (mixerRateHz == 0) return 0;
    const double semitoneOffset =
        static_cast<int>(pitchKey) - 48 + static_cast<int>(coarseTuneSemitones);
    const double rate =
        static_cast<double>(mixerRateHz) * std::pow(2.0, semitoneOffset / 12.0);
    return static_cast<uint32_t>(std::llround(rate));
}

std::map<uint16_t, std::vector<uint8_t>> TraceWm2kBank1PitchKeys(const LoadedRom& rom) {
    if (!rom.profile) return {};
    const auto bankIt = std::find_if(
        rom.profile->banks.begin(),
        rom.profile->banks.end(),
        [](const BankDefinition& bank) { return bank.bankId == 1; });
    if (bankIt == rom.profile->banks.end()) return {};

    uint32_t bankSoundCount = 0;
    for (const auto& sound : rom.sounds) {
        if (sound.bankId == 1) {
            bankSoundCount = std::max<uint32_t>(bankSoundCount, sound.soundId + 1);
        }
    }
    return TraceAkiBankPitchKeys(rom, *bankIt, bankSoundCount);
}

uint32_t Wm2kRateFromPitch(uint8_t pitchKey) {
    const double rate = 11025.0 * std::pow(2.0, (static_cast<int>(pitchKey) - 0x1F) / 12.0);
    return static_cast<uint32_t>(std::llround(rate));
}

bool IsBlankRomByte(uint8_t value) {
    return value == 0x00 || value == 0xFF;
}

uint32_t Align16(uint32_t value) {
    return (value + 0x0FU) & ~0x0FU;
}

size_t Align16Size(size_t value) {
    return (value + 0x0FU) & ~static_cast<size_t>(0x0F);
}

uint32_t FindTrailingPaddingStart(const std::vector<uint8_t>& data) {
    size_t pos = data.size();
    while (pos > 0 && IsBlankRomByte(data[pos - 1])) --pos;
    return static_cast<uint32_t>(std::min<size_t>(data.size(), pos));
}

const BankDefinition* FindBankDefinition(const LoadedRom& rom, uint16_t bankId) {
    if (!rom.profile) return nullptr;
    for (const auto& bank : rom.profile->banks) {
        if (bank.bankId == bankId) return &bank;
    }
    return nullptr;
}


uint32_t ExpectedSoundCount(GameId game, uint16_t bankId) {
    if (game == GameId::WrestleMania2000) {
        switch (bankId) {
            case 0: return 46;
            case 1: return 147;
            case 2: return 45;
            default: return 0;
        }
    }
    if (game == GameId::VirtualProWrestling2) {
        switch (bankId) {
            case 0: return 46;
            case 1: return 119;
            case 2: return 10;
            case 3: return 92;
            case 4: return 87;
            case 5: return 36;
            case 6: return 63;
            case 7: return 63;
            default: return 0;
        }
    }
    return 0;
}

bool LooksLikeAkiBankAt(const std::vector<uint8_t>& rom,
                       uint32_t controlOffset,
                       uint32_t expectedCount,
                       uint32_t waveOffset) {
    if (controlOffset + 0x30 > rom.size() || waveOffset >= rom.size()) return false;
    if (!HasMagic(rom, controlOffset, kPtrTablesMagic, 15)) return false;
    const uint32_t count = ReadBe32(rom, controlOffset + 0x20);
    if (expectedCount != 0 && count != expectedCount) return false;
    if (count == 0 || count > 0x10000) return false;
    const uint32_t recordTableRelative = ReadBe32(rom, controlOffset + 0x2C);
    const uint64_t recordTableEnd = static_cast<uint64_t>(controlOffset) +
        recordTableRelative + static_cast<uint64_t>(count) * 4ULL;
    if (recordTableEnd > rom.size()) return false;

    uint32_t checked = 0;
    const uint32_t sampleLimit = std::min<uint32_t>(count, 8);
    for (uint32_t id = 0; id < count && checked < sampleLimit; ++id) {
        const uint32_t recordRelative = ReadBe32(rom, controlOffset + recordTableRelative + id * 4U);
        const uint64_t recordOffset = static_cast<uint64_t>(controlOffset) + recordRelative;
        if (recordOffset + 0x18ULL > rom.size()) return false;
        const uint32_t relativeWave = ReadBe32(rom, static_cast<size_t>(recordOffset));
        const uint32_t encodedBytes = ReadBe32(rom, static_cast<size_t>(recordOffset) + 4U);
        const uint32_t bookRelative = ReadBe32(rom, static_cast<size_t>(recordOffset) + 0x10U);
        if (encodedBytes == 0 || encodedBytes > 0x02000000 || (encodedBytes % 9U) != 0) return false;
        if (bookRelative == 0) return false;
        const uint64_t waveEnd = static_cast<uint64_t>(waveOffset) + relativeWave + encodedBytes;
        if (waveEnd > rom.size()) return false;
        ++checked;
    }
    return checked != 0;
}

std::vector<uint32_t> FindPtrTableCandidates(const std::vector<uint8_t>& rom) {
    std::vector<uint32_t> offsets;
    const size_t magicLength = std::strlen(kPtrTablesMagic);
    for (size_t pos = 0; pos + magicLength <= rom.size(); ++pos) {
        if (std::memcmp(rom.data() + pos, kPtrTablesMagic, magicLength) == 0) {
            offsets.push_back(static_cast<uint32_t>(pos));
            pos += magicLength - 1;
        }
    }
    return offsets;
}

RateConfidence ParseConfidenceText(std::string value) {
    value = Trim(value);
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    if (value == "reference" || value == "confirmed" || value == "confirmed reference") {
        return RateConfidence::ConfirmedReference;
    }
    if (value == "estimate" || value == "reference estimate") return RateConfidence::ReferenceEstimate;
    if (value == "rom-derived" || value == "rom derived") return RateConfidence::RomDerived;
    if (value == "manual" || value == "manual override") return RateConfidence::ManualOverride;
    return RateConfidence::Unknown;
}

int FindHeaderIndex(const std::vector<std::string>& header, const std::string& name) {
    for (size_t i = 0; i < header.size(); ++i) {
        std::string value = Trim(header[i]);
        std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
            return static_cast<char>(std::tolower(ch));
        });
        if (value == name) return static_cast<int>(i);
    }
    return -1;
}

std::string FieldOrEmpty(const std::vector<std::string>& row, int index) {
    if (index < 0 || static_cast<size_t>(index) >= row.size()) return {};
    return row[static_cast<size_t>(index)];
}

uint32_t ParseHexOffsetFlexible(const std::string& value) {
    std::string text = Trim(value);
    if (text.empty()) return 0;
    if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) text = text.substr(2);
    return static_cast<uint32_t>(std::stoul(text, nullptr, 16));
}

bool ComputeBankAllocation(const LoadedRom& rom,
                           const BankDefinition& bank,
                           BankAllocation& allocation,
                           std::string& error) {
    allocation = {};
    allocation.bankId = bank.bankId;
    allocation.controlStartOffset = bank.controlOffset;
    allocation.normalControlEndOffset = bank.waveOffset;
    allocation.waveStartOffset = bank.waveOffset;

    if (bank.controlOffset >= rom.z64.size() || bank.waveOffset >= rom.z64.size() ||
        bank.controlOffset >= bank.waveOffset) {
        error = "Bank " + Hex4(bank.bankId) + " has invalid configured CTL/TBL offsets.";
        return false;
    }

    // v0.4.1 correction:
    // The old v0.4 code treated everything between this bank's TBL start and
    // the next CTL as writable TBL capacity. That is wrong for AKI games: the
    // next bank's sequence object, and sometimes unrelated packed data, can sit
    // immediately after the last waveform and before the next CTL. Repacking a
    // bank must therefore use the bank's exact original waveform-data extent,
    // derived from its own records, unless the user enables Expert override.
    if (!HasMagic(rom.z64, bank.controlOffset, kPtrTablesMagic, 15)) {
        error = "Bank " + Hex4(bank.bankId) + " does not contain N64 PtrTablesV2 at ROM 0x" +
                Hex8(bank.controlOffset) + ".";
        return false;
    }

    const uint32_t count = ReadBe32(rom.z64, bank.controlOffset + 0x20);
    const uint32_t recordTableRelative = ReadBe32(rom.z64, bank.controlOffset + 0x2C);
    if (count == 0 || count > 0x10000) {
        error = "Invalid sound count while sizing bank " + Hex4(bank.bankId) + ".";
        return false;
    }

    const uint64_t recordTableEnd =
        static_cast<uint64_t>(bank.controlOffset) +
        recordTableRelative +
        static_cast<uint64_t>(count) * 4ULL;
    if (recordTableEnd > rom.z64.size()) {
        error = "Bank " + Hex4(bank.bankId) + " record table is outside the ROM while sizing TBL.";
        return false;
    }

    uint64_t maxWaveEnd = bank.waveOffset;
    for (uint32_t id = 0; id < count; ++id) {
        const uint32_t recordRelative =
            ReadBe32(rom.z64, bank.controlOffset + recordTableRelative + id * 4U);
        const uint64_t recordOffset = static_cast<uint64_t>(bank.controlOffset) + recordRelative;
        if (recordOffset + 8ULL > rom.z64.size()) {
            error = "Bank " + Hex4(bank.bankId) + " sound " + Hex4(id) +
                    " has an invalid control record while sizing TBL.";
            return false;
        }
        const uint32_t relativeWave = ReadBe32(rom.z64, static_cast<size_t>(recordOffset));
        const uint32_t encodedBytes = ReadBe32(rom.z64, static_cast<size_t>(recordOffset) + 4U);
        const uint64_t absoluteEnd =
            static_cast<uint64_t>(bank.waveOffset) + relativeWave + encodedBytes;
        if (absoluteEnd > rom.z64.size()) {
            error = "Bank " + Hex4(bank.bankId) + " sound " + Hex4(id) +
                    " extends outside the ROM while sizing TBL.";
            return false;
        }
        maxWaveEnd = std::max(maxWaveEnd, absoluteEnd);
    }

    if (maxWaveEnd <= bank.waveOffset || maxWaveEnd > rom.z64.size()) {
        error = "Bank " + Hex4(bank.bankId) + " has an invalid original TBL extent.";
        return false;
    }

    allocation.normalWaveEndOffset = static_cast<uint32_t>(maxWaveEnd);
    return true;
}

bool ValidateBlankExtension(const LoadedRom& rom,
                            uint32_t normalEnd,
                            uint32_t overrideEnd,
                            bool force,
                            const char* regionName,
                            std::string& error) {
    if (overrideEnd <= normalEnd || force) return true;
    if (overrideEnd > rom.z64.size()) {
        error = std::string(regionName) + " override end is outside the ROM.";
        return false;
    }
    for (uint32_t offset = normalEnd; offset < overrideEnd; ++offset) {
        if (!IsBlankRomByte(rom.z64[offset])) {
            error = std::string(regionName) + " override area is not blank at ROM 0x" +
                    Hex8(offset) + ". Enable Force only if you have manually verified this range is safe.";
            return false;
        }
    }
    return true;
}

bool ResolveBankWriteLimits(const LoadedRom& rom,
                            const BankAllocation& allocation,
                            const BankWriteOptions* options,
                            uint32_t& allowedControlEnd,
                            uint32_t& allowedWaveEnd,
                            bool& overrideUsed,
                            std::string& error) {
    allowedControlEnd = allocation.normalControlEndOffset;
    allowedWaveEnd = allocation.normalWaveEndOffset;
    overrideUsed = false;

    if (options && options->enableSizeOverride) {
        overrideUsed = true;
        if (options->controlEndOffset != 0) allowedControlEnd = options->controlEndOffset;
        if (options->waveEndOffset != 0) allowedWaveEnd = options->waveEndOffset;
    }

    if (allowedControlEnd <= allocation.controlStartOffset) {
        error = "CTL override end must be greater than the CTL start offset.";
        return false;
    }
    if (allowedWaveEnd <= allocation.waveStartOffset) {
        error = "TBL override end must be greater than the TBL start offset.";
        return false;
    }
    if (allowedControlEnd > rom.z64.size() || allowedWaveEnd > rom.z64.size()) {
        error = "CTL/TBL override end must be inside the current ROM file.";
        return false;
    }

    const bool force = options && options->enableSizeOverride && options->forceNonBlankOverride;
    if (!ValidateBlankExtension(rom, allocation.normalControlEndOffset, allowedControlEnd, force, "CTL", error)) {
        return false;
    }
    if (!ValidateBlankExtension(rom, allocation.normalWaveEndOffset, allowedWaveEnd, force, "TBL", error)) {
        return false;
    }
    return true;
}

} // namespace

uint32_t SoundRecord::decodedSampleCount() const {
    return (encodedBytes / 9U) * 16U;
}

uint32_t SoundRecord::slotCapacityBytes() const {
    return originalEncodedBytes != 0 ? originalEncodedBytes : encodedBytes;
}

uint32_t BankAllocation::normalControlCapacityBytes() const {
    return normalControlEndOffset > controlStartOffset
        ? normalControlEndOffset - controlStartOffset
        : 0;
}

uint32_t BankAllocation::normalWaveCapacityBytes() const {
    return normalWaveEndOffset > waveStartOffset
        ? normalWaveEndOffset - waveStartOffset
        : 0;
}

bool LabelDatabase::loadCsv(const std::filesystem::path& path, std::string* error) {
    labels_.clear();
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        if (error) *error = "Could not open label database: " + path.string();
        return false;
    }

    std::string line;
    bool header = true;
    size_t lineNumber = 0;
    try {
        while (std::getline(input, line)) {
            ++lineNumber;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (header) {
                header = false;
                continue;
            }
            if (Trim(line).empty()) continue;
            const auto fields = ParseCsvLine(line);
            if (fields.size() < 6) continue;

            const uint16_t bank = static_cast<uint16_t>(ParseHex(fields[0]));
            const uint16_t id = static_cast<uint16_t>(ParseHex(fields[1]));
            SoundLabel label;
            label.name = fields[2];
            if (!Trim(fields[3]).empty()) label.rate.primaryHz = static_cast<uint32_t>(std::stoul(fields[3]));
            const std::string confidence = Trim(fields[4]);
            if (confidence == "Reference") label.rate.confidence = RateConfidence::ConfirmedReference;
            else if (confidence == "Estimate") label.rate.confidence = RateConfidence::ReferenceEstimate;
            else label.rate.confidence = RateConfidence::Unknown;
            label.rate.method = confidence.empty() ? std::string{} : "AJ World reference list";
            label.rate.note = fields[5];
            labels_[(static_cast<uint32_t>(bank) << 16) | id] = std::move(label);
        }
    } catch (const std::exception& ex) {
        if (error) {
            *error = "Label database parse error at line " + std::to_string(lineNumber) + ": " + ex.what();
        }
        labels_.clear();
        return false;
    }
    return true;
}

std::optional<SoundLabel> LabelDatabase::find(uint16_t bankId, uint16_t soundId) const {
    const auto it = labels_.find((static_cast<uint32_t>(bankId) << 16) | soundId);
    if (it == labels_.end()) return std::nullopt;
    return it->second;
}

const GameProfile& WrestleMania2000Profile() {
    static const GameProfile profile{
        GameId::WrestleMania2000,
        "NWXE",
        "WWF WrestleMania 2000 (USA)",
        "",
        28800,
        {
            {0, 0x0119EA90, 0x011A0C20, 0x00000000, "Instruments and miscellaneous sounds"},
            {1, 0x012B34E0, 0x012B9680, 0x012B1EB0, "Game sounds and commentary"},
            {2, 0x014407C0, 0x01442E20, 0x0143FD70, "Entrance themes"},
        },
    };
    return profile;
}

const GameProfile& VirtualProWrestling2Profile() {
    static const GameProfile profile{
        GameId::VirtualProWrestling2,
        "NA2J",
        "Virtual Pro-Wrestling 2: Oudou Keishou (Japan)",
        "82dd25a044689eab57ab362fe10c0da6388c217a",
        28800,
        {
            {0, 0x0133AC80, 0x0133CE10, 0x00000000, "Musical sounds and effects"},
            {1, 0x0144FD30, 0x01454C20, 0x0144E0A0, "Game sounds"},
            {2, 0x0156EA30, 0x0156F2E0, 0x0156E7D0, "Streamed entrance themes"},
            {3, 0x01C98A10, 0x01C9C700, 0x01C97400, "Announcer voices 1"},
            {4, 0x01D0C170, 0x01D0FB10, 0x01D0AC40, "Announcer voices 2"},
            {5, 0x01E487B0, 0x01E49FB0, 0x01E47EF0, "Announcer voices 3"},
            {6, 0x01E90700, 0x01E930D0, 0x01E90030, "Wrestler voices A"},
            {7, 0x01EDCAE0, 0x01EDF4B0, 0x01EDC410, "Wrestler voices B"},
        },
    };
    return profile;
}

const GameProfile* DetectProfile(const std::string& gameCode) {
    if (gameCode == WrestleMania2000Profile().gameCode) return &WrestleMania2000Profile();
    if (gameCode == VirtualProWrestling2Profile().gameCode) return &VirtualProWrestling2Profile();
    return nullptr;
}

bool LoadRom(const std::filesystem::path& path, LoadedRom& out, std::string& error) {
    out = {};
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) {
        error = "Could not open ROM: " + path.string();
        return false;
    }
    const auto size = input.tellg();
    if (size < 0x40) {
        error = "The selected file is too small to be an N64 ROM.";
        return false;
    }
    input.seekg(0);
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        error = "Could not read the complete ROM file.";
        return false;
    }

    RomByteOrder order = RomByteOrder::Unknown;
    if (std::equal(kZ64Magic.begin(), kZ64Magic.end(), bytes.begin())) {
        order = RomByteOrder::Z64BigEndian;
    } else if (std::equal(kV64Magic.begin(), kV64Magic.end(), bytes.begin())) {
        order = RomByteOrder::V64ByteSwapped;
        for (size_t i = 0; i + 1 < bytes.size(); i += 2) std::swap(bytes[i], bytes[i + 1]);
    } else if (std::equal(kN64Magic.begin(), kN64Magic.end(), bytes.begin())) {
        order = RomByteOrder::N64LittleEndian;
        for (size_t i = 0; i + 3 < bytes.size(); i += 4) {
            std::swap(bytes[i], bytes[i + 3]);
            std::swap(bytes[i + 1], bytes[i + 2]);
        }
    } else {
        error = "Unsupported or unrecognized N64 ROM byte order.";
        return false;
    }

    out.sourcePath = path;
    out.originalByteOrder = order;
    out.z64 = std::move(bytes);
    out.title = CleanAscii(out.z64.data() + 0x20, 20);
    out.gameCode = CleanAscii(out.z64.data() + 0x3B, 4);
    out.sha1 = Sha1Hex(out.z64);
    const GameProfile* detectedProfile = DetectProfile(out.gameCode);
    if (!detectedProfile) {
        error = "Unsupported game code '" + out.gameCode + "'. Version 0.5 supports NWXE and NA2J only.";
        return false;
    }
    out.customProfile = *detectedProfile;
    out.profile = &out.customProfile;
    return true;
}

bool ParseAkiBanks(LoadedRom& rom, const LabelDatabase* labels, std::string& error) {
    if (!rom.profile) {
        error = "No AKI game profile is selected.";
        return false;
    }
    rom.sounds.clear();

    try {
        bool needsAutoDetect = false;
        for (const auto& bank : rom.profile->banks) {
            if (!HasMagic(rom.z64, bank.controlOffset, kPtrTablesMagic, 15)) {
                needsAutoDetect = true;
                break;
            }
        }
        if (needsAutoDetect) {
            std::string detectError;
            if (!AutoDetectSoundBankLocations(rom, detectError)) {
                error = "Configured sound locations failed and auto-detection could not recover them: " + detectError;
                rom.sounds.clear();
                return false;
            }
        }

        for (const auto& bank : rom.profile->banks) {
            if (!HasMagic(rom.z64, bank.controlOffset, kPtrTablesMagic, 15)) {
                error = "Bank " + Hex4(bank.bankId) + " does not contain N64 PtrTablesV2 at ROM 0x" + Hex8(bank.controlOffset) + ".";
                rom.sounds.clear();
                return false;
            }
            const uint32_t count = ReadBe32(rom.z64, bank.controlOffset + 0x20);
            const uint32_t tuningTableRelative = ReadBe32(rom.z64, bank.controlOffset + 0x24);
            const uint32_t tuningTableEndRelative = ReadBe32(rom.z64, bank.controlOffset + 0x28);
            const uint32_t recordTableRelative = ReadBe32(rom.z64, bank.controlOffset + 0x2C);
            if (count == 0 || count > 0x10000) {
                error = "Invalid sound count in bank " + Hex4(bank.bankId) + ".";
                rom.sounds.clear();
                return false;
            }
            const uint64_t pointerTableEnd =
                static_cast<uint64_t>(bank.controlOffset) +
                recordTableRelative +
                static_cast<uint64_t>(count) * 4;
            if (pointerTableEnd > rom.z64.size()) {
                error = "Bank " + Hex4(bank.bankId) + " record table is outside the ROM.";
                rom.sounds.clear();
                return false;
            }

            const bool hasTuningTable =
                tuningTableRelative != 0 &&
                tuningTableRelative <= tuningTableEndRelative &&
                static_cast<uint64_t>(tuningTableRelative) + count <=
                    tuningTableEndRelative &&
                static_cast<uint64_t>(bank.controlOffset) +
                        tuningTableRelative + count <=
                    rom.z64.size();

            for (uint32_t id = 0; id < count; ++id) {
                const uint32_t recordRelative = ReadBe32(rom.z64, bank.controlOffset + recordTableRelative + id * 4);
                const uint32_t recordOffset = bank.controlOffset + recordRelative;
                // AKI N64 PtrTablesV2 waveform records are 0x18-byte pointer records.
                // Predictor books and optional loop state are stored elsewhere in the CTL and
                // referenced by bank-relative offsets at +0x10 and +0x0C respectively.
                if (recordOffset + 0x18 > rom.z64.size()) {
                    error = "Bank " + Hex4(bank.bankId) + " sound " + Hex4(id) + " has an invalid control record.";
                    rom.sounds.clear();
                    return false;
                }

                SoundRecord sound;
                sound.bankId = bank.bankId;
                sound.soundId = static_cast<uint16_t>(id);
                sound.controlRecordOffset = recordOffset;
                const uint32_t relativeWave = ReadBe32(rom.z64, recordOffset);
                sound.waveDataOffset = bank.waveOffset + relativeWave;
                sound.encodedBytes = ReadBe32(rom.z64, recordOffset + 4);
                sound.originalEncodedBytes = sound.encodedBytes;

                const uint32_t loopRelative = ReadBe32(rom.z64, recordOffset + 0x0C);
                if (loopRelative != 0) {
                    const uint64_t loopOffset = static_cast<uint64_t>(bank.controlOffset) + loopRelative;
                    if (loopOffset + 12 > rom.z64.size()) {
                        error = "Bank " + Hex4(bank.bankId) + " sound " + Hex4(id) + " has an invalid loop pointer.";
                        rom.sounds.clear();
                        return false;
                    }
                    sound.loopStart = ReadBe32(rom.z64, static_cast<size_t>(loopOffset));
                    sound.loopEnd = ReadBe32(rom.z64, static_cast<size_t>(loopOffset) + 4);
                }

                const uint32_t bookRelative = ReadBe32(rom.z64, recordOffset + 0x10);
                const uint64_t bookOffset = static_cast<uint64_t>(bank.controlOffset) + bookRelative;
                if (bookRelative == 0 || bookOffset + 8 > rom.z64.size()) {
                    error = "Bank " + Hex4(bank.bankId) + " sound " + Hex4(id) + " has an invalid predictor-book pointer.";
                    rom.sounds.clear();
                    return false;
                }
                sound.predictorOrder = ReadBe32(rom.z64, static_cast<size_t>(bookOffset));
                sound.predictorCount = ReadBe32(rom.z64, static_cast<size_t>(bookOffset) + 4);
                if (hasTuningTable) {
                    const uint8_t rawTune =
                        rom.z64[bank.controlOffset + tuningTableRelative + id];
                    sound.coarseTuneSemitones =
                        rawTune < 0x80
                            ? static_cast<int16_t>(rawTune)
                            : static_cast<int16_t>(static_cast<int>(rawTune) - 256);
                }

                const uint64_t bookValues = static_cast<uint64_t>(sound.predictorOrder) * sound.predictorCount * 8;
                const uint64_t bookEnd = bookOffset + 8 + bookValues * 2;
                const uint64_t waveEnd = static_cast<uint64_t>(sound.waveDataOffset) + sound.encodedBytes;
                if (sound.predictorOrder == 0 || sound.predictorCount == 0 || bookValues > 0x10000 ||
                    bookEnd > rom.z64.size() || waveEnd > rom.z64.size()) {
                    error = "Bank " + Hex4(bank.bankId) + " sound " + Hex4(id) + " contains invalid VADPCM metadata.";
                    rom.sounds.clear();
                    return false;
                }
                sound.predictorBook.reserve(static_cast<size_t>(bookValues));
                for (uint64_t coefficient = 0; coefficient < bookValues; ++coefficient) {
                    sound.predictorBook.push_back(ReadBeS16(rom.z64, static_cast<size_t>(bookOffset) + 8 + static_cast<size_t>(coefficient) * 2));
                }

                if (labels) {
                    if (const auto label = labels->find(sound.bankId, sound.soundId)) sound.label = *label;
                }
                rom.sounds.push_back(std::move(sound));
            }
        }
    } catch (const std::exception& ex) {
        error = std::string("Failed to parse AKI sound banks: ") + ex.what();
        rom.sounds.clear();
        return false;
    }

    ApplyProfileRateRules(rom);
    return true;
}

void ApplyProfileRateRules(LoadedRom& rom) {
    if (!rom.profile) return;

    if (rom.profile->id == GameId::VirtualProWrestling2) {
        // Apply bank-wide rates from the AJ World reference before adding ROM evidence.
        for (auto& sound : rom.sounds) {
            if (sound.label.rate.primaryHz) continue;
            if (sound.bankId == 2) {
                sound.label.rate.primaryHz = 22050;
                sound.label.rate.confidence = RateConfidence::ConfirmedReference;
                sound.label.rate.method = "AJ World VPW2 Bank 02 reference";
            } else if (sound.bankId >= 3 && sound.bankId <= 5) {
                sound.label.rate.primaryHz = 7000;
                sound.label.rate.confidence = RateConfidence::ReferenceEstimate;
                sound.label.rate.method = "AJ World VPW2 announcer-bank estimate";
                sound.label.rate.note =
                    "The original reference labels these banks as 7000 Hz with uncertainty.";
            } else if (sound.bankId == 6 || sound.bankId == 7) {
                sound.label.rate.primaryHz = 11025;
                sound.label.rate.confidence = RateConfidence::ConfirmedReference;
                sound.label.rate.method = "AJ World VPW2 wrestler-voice bank reference";
            }
        }

        for (const auto& bank : rom.profile->banks) {
            if (bank.sequenceObjectOffset == 0) continue;

            uint32_t bankSoundCount = 0;
            for (const auto& sound : rom.sounds) {
                if (sound.bankId == bank.bankId) {
                    bankSoundCount =
                        std::max<uint32_t>(bankSoundCount, sound.soundId + 1);
                }
            }
            if (bankSoundCount == 0) continue;

            const auto pitches =
                TraceAkiBankPitchKeys(rom, bank, bankSoundCount);
            for (auto& sound : rom.sounds) {
                if (sound.bankId != bank.bankId) continue;
                const auto pitchIt = pitches.find(sound.soundId);
                if (pitchIt == pitches.end() || pitchIt->second.empty()) continue;

                sound.pitchKeys = pitchIt->second;
                std::vector<uint32_t> derived;
                for (const uint8_t key : sound.pitchKeys) {
                    const uint32_t rate = AkiPlaybackRateFromPitch(
                        rom.profile->mixerRateHz,
                        key,
                        sound.coarseTuneSemitones);
                    if (rate != 0 &&
                        std::find(derived.begin(), derived.end(), rate) ==
                            derived.end()) {
                        derived.push_back(rate);
                    }
                }
                if (derived.empty()) continue;

                if (sound.label.rate.confidence ==
                        RateConfidence::ConfirmedReference &&
                    sound.label.rate.primaryHz) {
                    for (const uint32_t rate : derived) {
                        AddAlternateUnique(sound.label.rate, rate);
                    }
                    sound.label.rate.note +=
                        (sound.label.rate.note.empty() ? "" : " ") +
                        std::string(
                            "ROM playback equivalent from the SFX pitch key "
                            "and per-wave coarse tuning: ") +
                        std::to_string(derived.front()) + " Hz.";
                } else {
                    const auto oldEstimate = sound.label.rate.primaryHz;
                    sound.label.rate.primaryHz = derived.front();
                    sound.label.rate.alternateHz.clear();
                    for (size_t i = 1; i < derived.size(); ++i) {
                        AddAlternateUnique(sound.label.rate, derived[i]);
                    }
                    sound.label.rate.confidence = RateConfidence::RomDerived;
                    sound.label.rate.method =
                        "VPW2 SFX script + per-wave coarse tuning";
                    if (oldEstimate && *oldEstimate != derived.front()) {
                        sound.label.rate.note +=
                            (sound.label.rate.note.empty() ? "" : " ") +
                            std::string("Reference estimate was ") +
                            std::to_string(*oldEstimate) + " Hz.";
                    }
                }
            }
        }
        return;
    }

    if (rom.profile->id == GameId::WrestleMania2000) {
        const auto pitches = TraceWm2kBank1PitchKeys(rom);
        for (auto& sound : rom.sounds) {
            if (sound.bankId == 2 && !sound.label.rate.primaryHz) {
                sound.label.rate.primaryHz = 7200;
                sound.label.rate.confidence = RateConfidence::RomDerived;
                sound.label.rate.method = "WM2000 theme-bank ROM tuning";
                sound.label.rate.note = "ROM-derived replacement/import rate; resolves the old 7000/7350 estimate.";
            }
            if (sound.bankId != 1) continue;
            const auto it = pitches.find(sound.soundId);
            if (it == pitches.end() || it->second.empty()) continue;

            sound.pitchKeys = it->second;
            std::vector<uint32_t> derived;
            for (const uint8_t key : it->second) {
                const uint32_t rate = Wm2kRateFromPitch(key);
                if (std::find(derived.begin(), derived.end(), rate) == derived.end()) derived.push_back(rate);
            }
            if (derived.empty()) continue;

            if (sound.label.rate.confidence == RateConfidence::ConfirmedReference && sound.label.rate.primaryHz) {
                for (uint32_t rate : derived) AddAlternateUnique(sound.label.rate, rate);
                if (sound.label.rate.method.empty()) sound.label.rate.method = "AJ World confirmed rate";
                sound.label.rate.note += (sound.label.rate.note.empty() ? "" : " ") +
                    std::string("ROM script playback equivalent: ") + std::to_string(derived.front()) + " Hz.";
            } else {
                const auto oldEstimate = sound.label.rate.primaryHz;
                sound.label.rate.primaryHz = derived.front();
                sound.label.rate.alternateHz.clear();
                for (size_t i = 1; i < derived.size(); ++i) AddAlternateUnique(sound.label.rate, derived[i]);
                sound.label.rate.confidence = RateConfidence::RomDerived;
                sound.label.rate.method = "WM2000 SFX selector + pitch-key trace";
                if (oldEstimate && *oldEstimate != derived.front()) {
                    sound.label.rate.note += (sound.label.rate.note.empty() ? "" : " ") +
                        std::string("Reference estimate was ") + std::to_string(*oldEstimate) + " Hz.";
                }
            }
        }
    }
}

bool GetBankAllocation(const LoadedRom& rom, uint16_t bankId, BankAllocation& allocation, std::string& error) {
    error.clear();
    const BankDefinition* bank = FindBankDefinition(rom, bankId);
    if (!bank) {
        error = "Unknown bank " + Hex4(bankId) + ".";
        allocation = {};
        return false;
    }
    return ComputeBankAllocation(rom, *bank, allocation, error);
}

std::vector<int16_t> DecodeSelectedSound(const LoadedRom& rom, const SoundRecord& sound, std::string& error) {
    error.clear();
    if (sound.predictorOrder != 2) {
        error = "Version 0.1 currently supports standard order-2 Nintendo VADPCM only.";
        return {};
    }
    if (sound.predictorCount == 0 || sound.predictorBook.size() < static_cast<size_t>(sound.predictorCount) * 16) {
        error = "The sound has an invalid predictor book.";
        return {};
    }
    if (static_cast<uint64_t>(sound.waveDataOffset) + sound.encodedBytes > rom.z64.size()) {
        error = "The sound's encoded data lies outside the ROM.";
        return {};
    }

    const uint32_t completeFrames = sound.encodedBytes / 9U;
    std::vector<int16_t> output;
    output.reserve(static_cast<size_t>(completeFrames) * 16);
    int32_t historyMostRecent = 0;
    int32_t historySecond = 0;

    for (uint32_t frameIndex = 0; frameIndex < completeFrames; ++frameIndex) {
        const size_t frameOffset = static_cast<size_t>(sound.waveDataOffset) + static_cast<size_t>(frameIndex) * 9;
        const uint8_t header = rom.z64[frameOffset];
        const uint32_t shift = header >> 4;
        const uint32_t predictor = header & 0x0F;
        if (predictor >= sound.predictorCount || shift > 15) {
            error = "Invalid VADPCM frame header at encoded frame " + std::to_string(frameIndex) + ".";
            return {};
        }

        const int32_t scale = 1 << shift;
        std::array<int32_t, 16> residuals{};
        for (int byteIndex = 0; byteIndex < 8; ++byteIndex) {
            const uint8_t packed = rom.z64[frameOffset + 1 + byteIndex];
            int32_t high = packed >> 4;
            int32_t low = packed & 0x0F;
            if (high >= 8) high -= 16;
            if (low >= 8) low -= 16;
            residuals[byteIndex * 2] = high * scale;
            residuals[byteIndex * 2 + 1] = low * scale;
        }

        const size_t bookBase = static_cast<size_t>(predictor) * 16;
        const int16_t* first = sound.predictorBook.data() + bookBase;
        const int16_t* second = sound.predictorBook.data() + bookBase + 8;

        for (int group = 0; group < 2; ++group) {
            std::array<int16_t, 8> decoded{};
            const int base = group * 8;
            for (int i = 0; i < 8; ++i) {
                int64_t accumulator = static_cast<int64_t>(first[i]) * historySecond +
                                      static_cast<int64_t>(second[i]) * historyMostRecent;
                for (int j = 0; j < i; ++j) {
                    accumulator += static_cast<int64_t>(second[i - j - 1]) * residuals[base + j];
                }
                const int32_t predicted = static_cast<int32_t>(accumulator >> 11);
                decoded[i] = Clamp16(residuals[base + i] + predicted);
                output.push_back(decoded[i]);
            }
            historySecond = decoded[6];
            historyMostRecent = decoded[7];
        }
    }
    return output;
}


bool ReadPcm16Wav(const std::filesystem::path& path,
                  WavPcm16& wav,
                  std::string& error) {
    error.clear();
    wav = {};

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "Could not open WAV file: " + path.string();
        return false;
    }
    input.seekg(0, std::ios::end);
    const std::streamoff length = input.tellg();
    if (length < 44 || length > static_cast<std::streamoff>(std::numeric_limits<uint32_t>::max())) {
        error = "The WAV file has an invalid or unsupported size.";
        return false;
    }
    input.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<size_t>(length));
    input.read(reinterpret_cast<char*>(bytes.data()), length);
    if (!input) {
        error = "Failed while reading the WAV file.";
        return false;
    }

    if (std::memcmp(bytes.data(), "RIFF", 4) != 0 ||
        std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
        error = "The selected file is not a RIFF/WAVE file.";
        return false;
    }

    size_t fmtOffset = 0;
    uint32_t fmtSize = 0;
    size_t dataOffset = 0;
    uint32_t dataSize = 0;
    size_t position = 12;
    while (position + 8 <= bytes.size()) {
        const uint32_t chunkSize = ReadLe32(bytes, position + 4);
        const size_t payload = position + 8;
        const uint64_t chunkEnd = static_cast<uint64_t>(payload) + chunkSize;
        if (chunkEnd > bytes.size()) {
            error = "The WAV file contains a truncated chunk.";
            return false;
        }
        if (std::memcmp(bytes.data() + position, "fmt ", 4) == 0) {
            fmtOffset = payload;
            fmtSize = chunkSize;
        } else if (std::memcmp(bytes.data() + position, "data", 4) == 0) {
            dataOffset = payload;
            dataSize = chunkSize;
        }
        position = static_cast<size_t>(chunkEnd + (chunkSize & 1U));
    }

    if (fmtOffset == 0 || fmtSize < 16 || dataOffset == 0) {
        error = "The WAV file is missing a valid fmt or data chunk.";
        return false;
    }

    const uint16_t format = ReadLe16(bytes, fmtOffset);
    const uint16_t channels = ReadLe16(bytes, fmtOffset + 2);
    const uint32_t sampleRate = ReadLe32(bytes, fmtOffset + 4);
    const uint16_t blockAlign = ReadLe16(bytes, fmtOffset + 12);
    const uint16_t bitsPerSample = ReadLe16(bytes, fmtOffset + 14);

    if (format != 1) {
        error = "Only uncompressed integer PCM WAV files are supported.";
        return false;
    }
    if (channels != 1 && channels != 2) {
        error = "Only mono or stereo WAV files are supported.";
        return false;
    }
    if (bitsPerSample != 16 || blockAlign != channels * 2U) {
        error = "Version 0.3 imports 16-bit PCM WAV files only.";
        return false;
    }
    if (sampleRate == 0) {
        error = "The WAV file declares a zero sample rate.";
        return false;
    }
    if (dataSize % blockAlign != 0) {
        error = "The WAV data size is not aligned to complete PCM frames.";
        return false;
    }

    const size_t frames = dataSize / blockAlign;
    if (frames == 0) {
        error = "The WAV file contains no PCM samples.";
        return false;
    }
    wav.sampleRate = sampleRate;
    wav.sourceChannels = channels;
    wav.monoSamples.reserve(frames);
    for (size_t frame = 0; frame < frames; ++frame) {
        const size_t sampleOffset = dataOffset + frame * blockAlign;
        const int16_t left = static_cast<int16_t>(ReadLe16(bytes, sampleOffset));
        if (channels == 1) {
            wav.monoSamples.push_back(left);
        } else {
            const int16_t right = static_cast<int16_t>(ReadLe16(bytes, sampleOffset + 2));
            const int32_t mixed = (static_cast<int32_t>(left) +
                                   static_cast<int32_t>(right)) / 2;
            wav.monoSamples.push_back(static_cast<int16_t>(mixed));
        }
    }
    return true;
}

bool EncodePcmWithOriginalBook(const SoundRecord& sound,
                               const std::vector<int16_t>& samples,
                               std::vector<uint8_t>& encoded,
                               uint32_t& paddedSamples,
                               std::string& error) {
    error.clear();
    encoded.clear();
    paddedSamples = 0;

    if (samples.empty()) {
        error = "The replacement waveform contains no samples.";
        return false;
    }
    if (sound.predictorOrder != 2) {
        error = "Replacement currently supports standard order-2 Nintendo VADPCM only.";
        return false;
    }
    if (sound.predictorCount == 0 || sound.predictorCount > 16 ||
        sound.predictorBook.size() <
            static_cast<size_t>(sound.predictorCount) * 16U) {
        error = "The selected sound has an unsupported predictor book.";
        return false;
    }
    const uint64_t frameCount64 =
        (static_cast<uint64_t>(samples.size()) + 15U) / 16U;
    if (frameCount64 > std::numeric_limits<uint32_t>::max() / 9U) {
        error = "The replacement waveform is too large.";
        return false;
    }
    const uint32_t frameCount = static_cast<uint32_t>(frameCount64);
    paddedSamples = frameCount * 16U;
    encoded.reserve(static_cast<size_t>(frameCount) * 9U);

    int32_t historyMostRecent = 0;
    int32_t historySecond = 0;

    for (uint32_t frameIndex = 0; frameIndex < frameCount; ++frameIndex) {
        std::array<int16_t, 16> target{};
        for (size_t i = 0; i < target.size(); ++i) {
            const uint64_t sourceIndex =
                static_cast<uint64_t>(frameIndex) * 16U + i;
            if (sourceIndex < samples.size()) {
                target[i] = samples[static_cast<size_t>(sourceIndex)];
            }
        }

        long double bestError =
            std::numeric_limits<long double>::infinity();
        std::array<uint8_t, 9> bestBytes{};
        int32_t bestHistoryMostRecent = historyMostRecent;
        int32_t bestHistorySecond = historySecond;

        for (uint32_t predictor = 0;
             predictor < sound.predictorCount;
             ++predictor) {
            const size_t bookBase = static_cast<size_t>(predictor) * 16U;
            const int16_t* first = sound.predictorBook.data() + bookBase;
            const int16_t* second = sound.predictorBook.data() + bookBase + 8U;

            for (uint32_t shift = 0; shift <= 12; ++shift) {
                const int32_t scale = 1 << shift;
                int32_t candidateMostRecent = historyMostRecent;
                int32_t candidateSecond = historySecond;
                std::array<int32_t, 16> residuals{};
                std::array<int8_t, 16> nibbles{};
                long double squaredError = 0.0L;

                for (int group = 0; group < 2; ++group) {
                    std::array<int16_t, 8> reconstructed{};
                    const int base = group * 8;
                    for (int i = 0; i < 8; ++i) {
                        int64_t accumulator =
                            static_cast<int64_t>(first[i]) *
                                candidateSecond +
                            static_cast<int64_t>(second[i]) *
                                candidateMostRecent;
                        for (int j = 0; j < i; ++j) {
                            accumulator +=
                                static_cast<int64_t>(
                                    second[i - j - 1]) *
                                residuals[base + j];
                        }
                        const int32_t predicted =
                            static_cast<int32_t>(accumulator >> 11);
                        const int64_t difference =
                            static_cast<int64_t>(target[base + i]) -
                            predicted;

                        int64_t quantized = 0;
                        if (difference >= 0) {
                            quantized =
                                (difference + scale / 2) / scale;
                        } else {
                            quantized =
                                -((-difference + scale / 2) / scale);
                        }
                        quantized =
                            std::clamp<int64_t>(quantized, -8, 7);
                        nibbles[base + i] =
                            static_cast<int8_t>(quantized);
                        residuals[base + i] =
                            static_cast<int32_t>(quantized) * scale;

                        reconstructed[i] = Clamp16(
                            predicted + residuals[base + i]);
                        const int64_t errorValue =
                            static_cast<int64_t>(target[base + i]) -
                            reconstructed[i];
                        squaredError +=
                            static_cast<long double>(errorValue) *
                            static_cast<long double>(errorValue);
                    }
                    candidateSecond = reconstructed[6];
                    candidateMostRecent = reconstructed[7];
                }

                if (squaredError < bestError) {
                    bestError = squaredError;
                    bestBytes[0] = static_cast<uint8_t>(
                        (shift << 4) | predictor);
                    for (int byteIndex = 0; byteIndex < 8; ++byteIndex) {
                        const uint8_t high = static_cast<uint8_t>(
                            nibbles[byteIndex * 2] & 0x0F);
                        const uint8_t low = static_cast<uint8_t>(
                            nibbles[byteIndex * 2 + 1] & 0x0F);
                        bestBytes[1 + byteIndex] =
                            static_cast<uint8_t>((high << 4) | low);
                    }
                    bestHistorySecond = candidateSecond;
                    bestHistoryMostRecent = candidateMostRecent;
                }
            }
        }

        encoded.insert(encoded.end(), bestBytes.begin(), bestBytes.end());
        historySecond = bestHistorySecond;
        historyMostRecent = bestHistoryMostRecent;
    }

    return true;
}

bool ReplaceSoundPcm(LoadedRom& rom,
                     SoundRecord& sound,
                     const WavPcm16& wav,
                     ReplacementResult& result,
                     std::string& error) {
    BankWriteOptions options;
    return ReplaceSoundPcm(rom, sound, wav, options, result, error);
}

bool ReplaceSoundPcm(LoadedRom& rom,
                     SoundRecord& sound,
                     const WavPcm16& wav,
                     const BankWriteOptions& options,
                     ReplacementResult& result,
                     std::string& error) {
    error.clear();
    result = {};

    if (sound.loopStart != 0 || sound.loopEnd != 0) {
        error =
            "Looped sounds are blocked in version 0.4 because their ADPCM "
            "loop-state history must also be rebuilt.";
        return false;
    }

    std::vector<uint8_t> encoded;
    uint32_t paddedSamples = 0;
    if (!EncodePcmWithOriginalBook(
            sound, wav.monoSamples, encoded, paddedSamples, error)) {
        return false;
    }

    const BankDefinition* bank = FindBankDefinition(rom, sound.bankId);
    if (!bank) {
        error = "Could not locate the selected sound's bank definition.";
        return false;
    }

    BankAllocation allocation;
    if (!ComputeBankAllocation(rom, *bank, allocation, error)) return false;

    uint32_t allowedControlEnd = 0;
    uint32_t allowedWaveEnd = 0;
    bool overrideUsed = false;
    if (!ResolveBankWriteLimits(rom, allocation, &options,
                                allowedControlEnd, allowedWaveEnd,
                                overrideUsed, error)) {
        return false;
    }

    const uint32_t normalTblCapacity = allocation.normalWaveCapacityBytes();
    const uint32_t allowedTblCapacity = allowedWaveEnd - allocation.waveStartOffset;

    size_t selectedIndex = std::numeric_limits<size_t>::max();
    for (size_t i = 0; i < rom.sounds.size(); ++i) {
        if (&rom.sounds[i] == &sound) {
            selectedIndex = i;
            break;
        }
    }
    if (selectedIndex == std::numeric_limits<size_t>::max()) {
        error = "The selected sound is not part of the loaded ROM state.";
        return false;
    }

    std::vector<size_t> bankIndices;
    for (size_t i = 0; i < rom.sounds.size(); ++i) {
        if (rom.sounds[i].bankId == sound.bankId) bankIndices.push_back(i);
    }
    std::sort(bankIndices.begin(), bankIndices.end(),
              [&](size_t lhs, size_t rhs) {
                  return rom.sounds[lhs].soundId < rom.sounds[rhs].soundId;
              });

    if (bankIndices.empty()) {
        error = "The selected bank contains no sounds.";
        return false;
    }

    std::map<size_t, std::vector<uint8_t>> waveBytes;
    uint32_t initialRelativeOffset = std::numeric_limits<uint32_t>::max();
    for (const size_t index : bankIndices) {
        const auto& item = rom.sounds[index];
        if (item.waveDataOffset < allocation.waveStartOffset) {
            error = "Bank " + Hex4(sound.bankId) + " sound " + Hex4(item.soundId) +
                    " has a wave offset before the bank TBL start.";
            return false;
        }
        const uint32_t relative = item.waveDataOffset - allocation.waveStartOffset;
        initialRelativeOffset = std::min(initialRelativeOffset, relative);

        if (index == selectedIndex) {
            waveBytes[index] = encoded;
            continue;
        }

        if (static_cast<uint64_t>(item.waveDataOffset) + item.encodedBytes > rom.z64.size()) {
            error = "Bank " + Hex4(sound.bankId) + " sound " + Hex4(item.soundId) +
                    " lies outside the ROM and cannot be repacked.";
            return false;
        }
        const auto begin = rom.z64.begin() + static_cast<std::ptrdiff_t>(item.waveDataOffset);
        waveBytes[index] = std::vector<uint8_t>(begin,
            begin + static_cast<std::ptrdiff_t>(item.encodedBytes));
    }

    if (initialRelativeOffset == std::numeric_limits<uint32_t>::max()) initialRelativeOffset = 0;
    initialRelativeOffset = Align16(initialRelativeOffset);

    std::vector<uint8_t> rebuiltTbl(static_cast<size_t>(initialRelativeOffset), 0);
    std::map<size_t, uint32_t> newRelativeOffsets;
    for (const size_t index : bankIndices) {
        const size_t aligned = Align16Size(rebuiltTbl.size());
        if (aligned > rebuiltTbl.size()) rebuiltTbl.resize(aligned, 0);
        if (rebuiltTbl.size() > std::numeric_limits<uint32_t>::max()) {
            error = "The rebuilt TBL is too large.";
            return false;
        }
        newRelativeOffsets[index] = static_cast<uint32_t>(rebuiltTbl.size());
        const auto& bytes = waveBytes[index];
        rebuiltTbl.insert(rebuiltTbl.end(), bytes.begin(), bytes.end());
    }

    // Do not add final alignment padding after the last waveform. Several AKI
    // banks have another sequence/control blob immediately after the exact last
    // ADPCM byte. Offsets for following waves are aligned before each wave;
    // nothing needs the bank TBL's final byte count to be 16-byte aligned.

    result.inputSampleRate = wav.sampleRate;
    result.inputSamples = static_cast<uint32_t>(wav.monoSamples.size());
    result.paddedSamples = paddedSamples;
    result.encodedBytes = static_cast<uint32_t>(encoded.size());
    result.slotCapacityBytes = sound.slotCapacityBytes();
    result.rebuiltTblBytes = static_cast<uint32_t>(rebuiltTbl.size());
    result.normalTblCapacityBytes = normalTblCapacity;
    result.allowedTblCapacityBytes = allowedTblCapacity;
    result.normalTblEndOffset = allocation.normalWaveEndOffset;
    result.allowedTblEndOffset = allowedWaveEnd;
    result.bankRepacked = true;
    result.sizeOverrideUsed = overrideUsed;

    if (rebuiltTbl.size() > allowedTblCapacity) {
        const uint64_t minimumEnd = static_cast<uint64_t>(allocation.waveStartOffset) + rebuiltTbl.size();
        const uint32_t suggestedEnd = Align16(static_cast<uint32_t>(std::min<uint64_t>(minimumEnd, std::numeric_limits<uint32_t>::max())));
        std::ostringstream out;
        out << "The rebuilt Bank " << Hex4(sound.bankId) << " TBL is too large by 0x"
            << std::uppercase << std::hex << std::setfill('0') << std::setw(8)
            << static_cast<uint32_t>(rebuiltTbl.size() - allowedTblCapacity)
            << " bytes.\n\nNormal TBL end: 0x" << Hex8(allocation.normalWaveEndOffset)
            << "\nAllowed TBL end: 0x" << Hex8(allowedWaveEnd)
            << "\nMinimum required end: 0x" << Hex8(static_cast<uint32_t>(minimumEnd))
            << "\nSuggested aligned TBL override end: 0x" << Hex8(suggestedEnd)
            << "\n\nEnable Expert override and enter that TBL end only if you have verified the range is free.";
        error = out.str();
        return false;
    }

    if (rebuiltTbl.empty()) {
        error = "The rebuilt TBL is empty.";
        return false;
    }
    if (static_cast<uint64_t>(allocation.waveStartOffset) + rebuiltTbl.size() > rom.z64.size()) {
        error = "The rebuilt TBL would write outside the ROM.";
        return false;
    }

    // Match N64 Sound Tool's practical model: rebuild the bank-local TBL,
    // rewrite every wave offset/length in the existing CTL, then inject the
    // rebuilt TBL back into the bank's allocated ROM range.
    auto fillBegin = rom.z64.begin() + static_cast<std::ptrdiff_t>(allocation.waveStartOffset);
    auto fillEnd = rom.z64.begin() + static_cast<std::ptrdiff_t>(allowedWaveEnd);
    // Clear only the exact allowed TBL extent. In normal mode that is the
    // original waveform-data extent, not the gap to the next CTL. Expert mode
    // may deliberately extend this range after the blank/force checks above.
    std::fill(fillBegin, fillEnd, 0);
    std::copy(rebuiltTbl.begin(), rebuiltTbl.end(), fillBegin);

    for (const size_t index : bankIndices) {
        auto& item = rom.sounds[index];
        const uint32_t relative = newRelativeOffsets[index];
        const uint32_t length = static_cast<uint32_t>(waveBytes[index].size());
        if (item.controlRecordOffset + 8 > rom.z64.size()) {
            error = "A control record lies outside the ROM while writing the rebuilt bank.";
            return false;
        }
        WriteBe32(rom.z64, item.controlRecordOffset, relative);
        WriteBe32(rom.z64, item.controlRecordOffset + 4, length);
        item.waveDataOffset = allocation.waveStartOffset + relative;
        item.encodedBytes = length;
    }

    sound.replacementEncoded = std::move(encoded);
    sound.replacementSampleRate = wav.sampleRate;
    sound.replacementPcmSamples = static_cast<uint32_t>(wav.monoSamples.size());
    sound.modified = true;
    return true;
}

bool RepairN64Crc6102(std::vector<uint8_t>& z64,
                      uint32_t& crc1,
                      uint32_t& crc2,
                      std::string& error) {
    error.clear();
    crc1 = 0;
    crc2 = 0;
    if (z64.size() < 0x101000) {
        error =
            "The ROM is too small for the standard N64 checksum region.";
        return false;
    }

    constexpr uint32_t seed = 0xF8CA4DDCU;
    uint32_t t1 = seed;
    uint32_t t2 = seed;
    uint32_t t3 = seed;
    uint32_t t4 = seed;
    uint32_t t5 = seed;
    uint32_t t6 = seed;

    try {
        for (size_t offset = 0x1000;
             offset < 0x101000;
             offset += 4) {
            const uint32_t value = ReadBe32(z64, offset);
            const uint32_t sum = t6 + value;
            if (sum < t6) ++t4;
            t6 = sum;
            t3 ^= value;
            const uint32_t rotated =
                RotateLeft32(value, value & 0x1FU);
            t5 += rotated;
            if (t2 > value) {
                t2 ^= rotated;
            } else {
                t2 ^= t6 ^ value;
            }
            t1 += t5 ^ value;
        }

        crc1 = t6 ^ t4 ^ t3;
        crc2 = t5 ^ t2 ^ t1;
        WriteBe32(z64, 0x10, crc1);
        WriteBe32(z64, 0x14, crc2);
    } catch (const std::exception& ex) {
        error = std::string("N64 checksum repair failed: ") + ex.what();
        return false;
    }
    return true;
}

bool SaveRomZ64(LoadedRom& rom,
                const std::filesystem::path& path,
                uint32_t& crc1,
                uint32_t& crc2,
                std::string& error) {
    if (!RepairN64Crc6102(rom.z64, crc1, crc2, error)) {
        return false;
    }

    std::ofstream output(path, std::ios::binary);
    if (!output) {
        error = "Could not create output ROM: " + path.string();
        return false;
    }
    output.write(
        reinterpret_cast<const char*>(rom.z64.data()),
        static_cast<std::streamsize>(rom.z64.size()));
    if (!output) {
        error = "Failed while writing the output ROM.";
        return false;
    }
    rom.sha1 = Sha1Hex(rom.z64);
    return true;
}


bool AutoDetectSoundBankLocations(LoadedRom& rom, std::string& error) {
    error.clear();
    if (!rom.profile) {
        error = "No AKI game profile is selected.";
        return false;
    }
    rom.customProfile = *rom.profile;
    rom.profile = &rom.customProfile;

    const auto candidates = FindPtrTableCandidates(rom.z64);
    if (candidates.empty()) {
        error = "No N64 PtrTablesV2 control blocks were found.";
        return false;
    }

    std::set<uint32_t> used;
    for (auto& bank : rom.customProfile.banks) {
        const uint32_t expectedCount = ExpectedSoundCount(rom.customProfile.id, bank.bankId);
        const int64_t waveDelta = static_cast<int64_t>(bank.waveOffset) - bank.controlOffset;
        const int64_t sequenceDelta = bank.sequenceObjectOffset == 0
            ? 0
            : static_cast<int64_t>(bank.sequenceObjectOffset) - bank.controlOffset;

        uint32_t bestControl = 0;
        for (const uint32_t candidate : candidates) {
            if (used.count(candidate)) continue;
            const int64_t guessedWave = static_cast<int64_t>(candidate) + waveDelta;
            if (guessedWave <= 0 || guessedWave > static_cast<int64_t>(rom.z64.size())) continue;
            if (!LooksLikeAkiBankAt(rom.z64, candidate, expectedCount, static_cast<uint32_t>(guessedWave))) continue;
            bestControl = candidate;
            break;
        }
        if (bestControl == 0) {
            error = "Could not auto-detect control block for bank " + Hex4(bank.bankId) +
                    " with the expected sound count " + std::to_string(expectedCount) + ".";
            return false;
        }
        used.insert(bestControl);
        bank.controlOffset = bestControl;
        bank.waveOffset = static_cast<uint32_t>(static_cast<int64_t>(bestControl) + waveDelta);
        if (bank.sequenceObjectOffset != 0) {
            const int64_t guessedSequence = static_cast<int64_t>(bestControl) + sequenceDelta;
            bank.sequenceObjectOffset = guessedSequence > 0 && guessedSequence < static_cast<int64_t>(rom.z64.size())
                ? static_cast<uint32_t>(guessedSequence)
                : 0;
        }
    }
    return true;
}

bool ImportMetadataCsv(LoadedRom& rom,
                       const std::filesystem::path& path,
                       std::string& error) {
    error.clear();
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "Could not open metadata CSV: " + path.string();
        return false;
    }
    std::string line;
    if (!std::getline(input, line)) {
        error = "The metadata CSV is empty.";
        return false;
    }
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const auto header = ParseCsvLine(line);
    const int bankColumn = FindHeaderIndex(header, "bank");
    const int idColumn = FindHeaderIndex(header, "id");
    const int nameColumn = FindHeaderIndex(header, "name");
    const int rateColumn = FindHeaderIndex(header, "rate_hz");
    const int confidenceColumn = FindHeaderIndex(header, "confidence");
    const int methodColumn = FindHeaderIndex(header, "method");
    int noteColumn = FindHeaderIndex(header, "notes");
    if (noteColumn < 0) noteColumn = FindHeaderIndex(header, "note");
    if (bankColumn < 0 || idColumn < 0) {
        error = "The metadata CSV must contain bank and id columns.";
        return false;
    }

    size_t applied = 0;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (Trim(line).empty()) continue;
        const auto fields = ParseCsvLine(line);
        const uint16_t bank = static_cast<uint16_t>(ParseHex(FieldOrEmpty(fields, bankColumn)));
        const uint16_t id = static_cast<uint16_t>(ParseHex(FieldOrEmpty(fields, idColumn)));
        auto it = std::find_if(rom.sounds.begin(), rom.sounds.end(), [&](const SoundRecord& sound) {
            return sound.bankId == bank && sound.soundId == id;
        });
        if (it == rom.sounds.end()) continue;
        if (nameColumn >= 0) it->label.name = FieldOrEmpty(fields, nameColumn);
        const std::string rate = Trim(FieldOrEmpty(fields, rateColumn));
        if (!rate.empty()) it->label.rate.primaryHz = static_cast<uint32_t>(std::stoul(rate));
        else it->label.rate.primaryHz.reset();
        if (confidenceColumn >= 0) it->label.rate.confidence = ParseConfidenceText(FieldOrEmpty(fields, confidenceColumn));
        if (methodColumn >= 0) it->label.rate.method = FieldOrEmpty(fields, methodColumn);
        if (noteColumn >= 0) it->label.rate.note = FieldOrEmpty(fields, noteColumn);
        ++applied;
    }
    if (applied == 0) {
        error = "No metadata rows matched the loaded ROM's bank/id list.";
        return false;
    }
    return true;
}

bool ExportHackProfileCsv(const LoadedRom& rom,
                          const std::filesystem::path& path,
                          std::string& error) {
    error.clear();
    if (!rom.profile) {
        error = "No ROM profile is loaded.";
        return false;
    }
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        error = "Could not create hack profile CSV: " + path.string();
        return false;
    }
    out << "kind,game_code,bank,id,name,rate_hz,confidence,method,control_offset,wave_offset,sequence_offset,description,note\r\n";
    for (const auto& bank : rom.profile->banks) {
        out << "bank," << CsvEscape(rom.profile->gameCode) << ','
            << Hex4(bank.bankId) << ",,,,,,0x" << Hex8(bank.controlOffset)
            << ",0x" << Hex8(bank.waveOffset)
            << ",0x" << Hex8(bank.sequenceObjectOffset)
            << ',' << CsvEscape(bank.description) << ",\r\n";
    }
    for (const auto& sound : rom.sounds) {
        out << "sound," << CsvEscape(rom.profile->gameCode) << ','
            << Hex4(sound.bankId) << ',' << Hex4(sound.soundId) << ','
            << CsvEscape(sound.label.name) << ',';
        if (sound.label.rate.primaryHz) out << *sound.label.rate.primaryHz;
        out << ',' << CsvEscape(RateConfidenceText(sound.label.rate.confidence))
            << ',' << CsvEscape(sound.label.rate.method)
            << ",,,,," << CsvEscape(sound.label.rate.note) << "\r\n";
    }
    if (!out) {
        error = "Failed while writing the hack profile CSV.";
        return false;
    }
    return true;
}

bool ImportHackProfileCsv(LoadedRom& rom,
                          const std::filesystem::path& path,
                          std::string& error) {
    error.clear();
    if (!rom.profile) {
        error = "No ROM profile is loaded.";
        return false;
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "Could not open hack profile CSV: " + path.string();
        return false;
    }
    std::string line;
    if (!std::getline(input, line)) {
        error = "The hack profile CSV is empty.";
        return false;
    }
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const auto header = ParseCsvLine(line);
    const int kindColumn = FindHeaderIndex(header, "kind");
    const int gameColumn = FindHeaderIndex(header, "game_code");
    const int bankColumn = FindHeaderIndex(header, "bank");
    const int idColumn = FindHeaderIndex(header, "id");
    const int nameColumn = FindHeaderIndex(header, "name");
    const int rateColumn = FindHeaderIndex(header, "rate_hz");
    const int confidenceColumn = FindHeaderIndex(header, "confidence");
    const int methodColumn = FindHeaderIndex(header, "method");
    const int controlColumn = FindHeaderIndex(header, "control_offset");
    const int waveColumn = FindHeaderIndex(header, "wave_offset");
    const int sequenceColumn = FindHeaderIndex(header, "sequence_offset");
    const int descriptionColumn = FindHeaderIndex(header, "description");
    int noteColumn = FindHeaderIndex(header, "note");
    if (noteColumn < 0) noteColumn = FindHeaderIndex(header, "notes");
    if (kindColumn < 0 || bankColumn < 0) {
        error = "The hack profile CSV must contain kind and bank columns.";
        return false;
    }

    struct PendingLabel {
        uint16_t bank = 0;
        uint16_t id = 0;
        SoundLabel label;
        bool hasRate = false;
    };
    std::vector<PendingLabel> labels;
    bool bankLocationsChanged = false;

    rom.customProfile = *rom.profile;
    rom.profile = &rom.customProfile;

    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (Trim(line).empty()) continue;
        const auto fields = ParseCsvLine(line);
        const std::string rowGame = Trim(FieldOrEmpty(fields, gameColumn));
        if (!rowGame.empty() && rowGame != rom.profile->gameCode) continue;
        std::string kind = Trim(FieldOrEmpty(fields, kindColumn));
        std::transform(kind.begin(), kind.end(), kind.begin(), [](unsigned char ch) {
            return static_cast<char>(std::tolower(ch));
        });
        const uint16_t bankId = static_cast<uint16_t>(ParseHex(FieldOrEmpty(fields, bankColumn)));
        if (kind == "bank") {
            auto bankIt = std::find_if(rom.customProfile.banks.begin(), rom.customProfile.banks.end(), [&](const BankDefinition& bank) {
                return bank.bankId == bankId;
            });
            if (bankIt == rom.customProfile.banks.end()) continue;
            const uint32_t control = ParseHexOffsetFlexible(FieldOrEmpty(fields, controlColumn));
            const uint32_t wave = ParseHexOffsetFlexible(FieldOrEmpty(fields, waveColumn));
            const uint32_t sequence = ParseHexOffsetFlexible(FieldOrEmpty(fields, sequenceColumn));
            if (control != 0 && wave != 0) {
                bankIt->controlOffset = control;
                bankIt->waveOffset = wave;
                bankIt->sequenceObjectOffset = sequence;
                bankLocationsChanged = true;
            }
            if (descriptionColumn >= 0) bankIt->description = FieldOrEmpty(fields, descriptionColumn);
        } else if (kind == "sound") {
            const std::string idText = FieldOrEmpty(fields, idColumn);
            if (Trim(idText).empty()) continue;
            PendingLabel pending;
            pending.bank = bankId;
            pending.id = static_cast<uint16_t>(ParseHex(idText));
            if (nameColumn >= 0) pending.label.name = FieldOrEmpty(fields, nameColumn);
            const std::string rate = Trim(FieldOrEmpty(fields, rateColumn));
            if (!rate.empty()) {
                pending.label.rate.primaryHz = static_cast<uint32_t>(std::stoul(rate));
                pending.hasRate = true;
            }
            if (confidenceColumn >= 0) pending.label.rate.confidence = ParseConfidenceText(FieldOrEmpty(fields, confidenceColumn));
            if (methodColumn >= 0) pending.label.rate.method = FieldOrEmpty(fields, methodColumn);
            if (noteColumn >= 0) pending.label.rate.note = FieldOrEmpty(fields, noteColumn);
            labels.push_back(std::move(pending));
        }
    }

    if (bankLocationsChanged) {
        if (!ParseAkiBanks(rom, nullptr, error)) return false;
    }

    size_t applied = 0;
    for (const auto& pending : labels) {
        auto it = std::find_if(rom.sounds.begin(), rom.sounds.end(), [&](const SoundRecord& sound) {
            return sound.bankId == pending.bank && sound.soundId == pending.id;
        });
        if (it == rom.sounds.end()) continue;
        it->label = pending.label;
        ++applied;
    }
    if (!labels.empty() && applied == 0) {
        error = "No sound label rows matched the loaded ROM after importing the profile.";
        return false;
    }
    return true;
}

bool WriteMonoPcm16Wav(const std::filesystem::path& path,
                       const std::vector<int16_t>& samples,
                       uint32_t sampleRate,
                       std::string& error) {
    if (sampleRate == 0) {
        error = "A non-zero sample rate is required.";
        return false;
    }
    if (samples.size() > (std::numeric_limits<uint32_t>::max() - 44U) / 2U) {
        error = "The decoded waveform is too large for a standard WAV file.";
        return false;
    }

    std::ofstream out(path, std::ios::binary);
    if (!out) {
        error = "Could not create WAV file: " + path.string();
        return false;
    }

    const uint32_t dataBytes = static_cast<uint32_t>(samples.size() * sizeof(int16_t));
    out.write("RIFF", 4);
    WriteLe32(out, 36U + dataBytes);
    out.write("WAVE", 4);
    out.write("fmt ", 4);
    WriteLe32(out, 16);
    WriteLe16(out, 1);
    WriteLe16(out, 1);
    WriteLe32(out, sampleRate);
    WriteLe32(out, sampleRate * 2U);
    WriteLe16(out, 2);
    WriteLe16(out, 16);
    out.write("data", 4);
    WriteLe32(out, dataBytes);
    for (const int16_t sample : samples) WriteLe16(out, static_cast<uint16_t>(sample));

    if (!out) {
        error = "Failed while writing WAV data.";
        return false;
    }
    return true;
}

bool ExportSoundToWav(const LoadedRom& rom,
                      const SoundRecord& sound,
                      uint32_t sampleRate,
                      const std::filesystem::path& path,
                      std::string& error) {
    const auto samples = DecodeSelectedSound(rom, sound, error);
    if (!error.empty()) return false;
    return WriteMonoPcm16Wav(path, samples, sampleRate, error);
}

bool ExportMetadataCsv(const LoadedRom& rom,
                       const std::filesystem::path& path,
                       std::string& error) {
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        error = "Could not create CSV file: " + path.string();
        return false;
    }
    out << "bank,id,name,rate_hz,confidence,method,alternate_rates,coarse_tune_semitones,pitch_keys,encoded_bytes,decoded_samples,control_record,wave_data,loop_start,loop_end,notes\r\n";
    for (const auto& sound : rom.sounds) {
        std::ostringstream alternates;
        for (size_t i = 0; i < sound.label.rate.alternateHz.size(); ++i) {
            if (i) alternates << ';';
            alternates << sound.label.rate.alternateHz[i];
        }
        std::ostringstream pitchKeys;
        for (size_t i = 0; i < sound.pitchKeys.size(); ++i) {
            if (i) pitchKeys << ' ';
            pitchKeys << "0x" << std::uppercase << std::hex
                      << std::setw(2) << std::setfill('0')
                      << static_cast<unsigned>(sound.pitchKeys[i])
                      << std::dec;
        }

        out << Hex4(sound.bankId) << ','
            << Hex4(sound.soundId) << ','
            << CsvEscape(sound.label.name) << ',';
        if (sound.label.rate.primaryHz) out << *sound.label.rate.primaryHz;
        out << ',' << CsvEscape(RateConfidenceText(sound.label.rate.confidence))
            << ',' << CsvEscape(sound.label.rate.method)
            << ',' << CsvEscape(alternates.str())
            << ',' << sound.coarseTuneSemitones
            << ',' << CsvEscape(pitchKeys.str())
            << ',' << sound.encodedBytes
            << ',' << sound.decodedSampleCount()
            << ",0x" << Hex8(sound.controlRecordOffset)
            << ",0x" << Hex8(sound.waveDataOffset)
            << ',' << sound.loopStart
            << ',' << sound.loopEnd
            << ',' << CsvEscape(sound.label.rate.note)
            << "\r\n";
    }
    if (!out) {
        error = "Failed while writing the metadata CSV.";
        return false;
    }
    return true;
}

std::string RateConfidenceText(RateConfidence confidence) {
    switch (confidence) {
        case RateConfidence::ConfirmedReference: return "Confirmed reference";
        case RateConfidence::RomDerived: return "ROM-derived";
        case RateConfidence::ReferenceEstimate: return "Reference estimate";
        case RateConfidence::ManualOverride: return "Manual override";
        default: return "Unknown";
    }
}

std::string Hex4(uint32_t value) {
    std::ostringstream out;
    out << std::uppercase << std::hex << std::setw(4) << std::setfill('0') << (value & 0xFFFFU);
    return out.str();
}

std::string Hex8(uint32_t value) {
    std::ostringstream out;
    out << std::uppercase << std::hex << std::setw(8) << std::setfill('0') << value;
    return out.str();
}

} // namespace aki
