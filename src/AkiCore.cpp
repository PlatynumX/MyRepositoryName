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

std::map<uint16_t, std::vector<uint8_t>> TraceWm2kBank1PitchKeys(const LoadedRom& rom) {
    std::map<uint16_t, std::vector<uint8_t>> result;
    constexpr uint32_t objectOffset = 0x012B1EB0;
    if (rom.z64.size() < objectOffset + 0x20) return result;

    try {
        const uint32_t wrapperCount = ReadBe32(rom.z64, objectOffset);
        const uint32_t selectorMapRelative = ReadBe32(rom.z64, objectOffset + 0x14);
        if (wrapperCount == 0 || wrapperCount > 0x1000) return result;
        if (selectorMapRelative < 0x20 || objectOffset + selectorMapRelative >= rom.z64.size()) return result;

        uint32_t bank1Count = 0;
        for (const auto& sound : rom.sounds) {
            if (sound.bankId == 1) bank1Count = std::max<uint32_t>(bank1Count, sound.soundId + 1);
        }
        if (bank1Count == 0 || objectOffset + selectorMapRelative + bank1Count * 2 > rom.z64.size()) return result;

        std::vector<uint16_t> selectorToWave(bank1Count);
        for (uint32_t i = 0; i < bank1Count; ++i) {
            selectorToWave[i] = ReadBe16(rom.z64, objectOffset + selectorMapRelative + i * 2);
        }

        std::vector<uint32_t> starts(wrapperCount);
        for (uint32_t i = 0; i < wrapperCount; ++i) {
            const size_t entry = objectOffset + 0x18 + i * 8;
            if (entry + 4 > rom.z64.size()) return result;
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
            const uint32_t endRelative = (wrapper + 1 < wrapperCount) ? starts[wrapper + 1] : selectorMapRelative;
            if (startRelative >= endRelative || objectOffset + endRelative > rom.z64.size()) continue;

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
                        if (pos + 1 < end) parameterLength += (rom.z64[pos + 1] & 0x80) ? 2 : 1;
                    } else {
                        const auto it = fixedLengths.find(opcode);
                        if (it == fixedLengths.end()) break;
                        parameterLength = static_cast<size_t>(it->second);
                    }
                    if (pos + parameterLength > end) break;
                    if (opcode == 0x81 && parameterLength > 0) {
                        if ((rom.z64[pos] & 0x80) && parameterLength >= 2) {
                            selector = ((rom.z64[pos] & 0x7F) << 8) | rom.z64[pos + 1];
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
                if (std::find(keys.begin(), keys.end(), pitchKey) == keys.end()) keys.push_back(pitchKey);
            }
        }
    } catch (...) {
        result.clear();
    }
    return result;
}

uint32_t Wm2kRateFromPitch(uint8_t pitchKey) {
    const double rate = 11025.0 * std::pow(2.0, (static_cast<int>(pitchKey) - 0x1F) / 12.0);
    return static_cast<uint32_t>(std::llround(rate));
}

} // namespace

uint32_t SoundRecord::decodedSampleCount() const {
    return (encodedBytes / 9U) * 16U;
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
        {
            {0, 0x0119EA90, 0x011A0C20, "Instruments and miscellaneous sounds"},
            {1, 0x012B34E0, 0x012B9680, "Game sounds and commentary"},
            {2, 0x014407C0, 0x01442E20, "Entrance themes"},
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
        {
            {0, 0x0133AC80, 0x0133CE10, "Musical sounds and effects"},
            {1, 0x0144FD30, 0x01454C20, "Game sounds"},
            {2, 0x0156EA30, 0x0156F2E0, "Streamed entrance themes"},
            {3, 0x01C98A10, 0x01C9C700, "Announcer voices 1"},
            {4, 0x01D0C170, 0x01D0FB10, "Announcer voices 2"},
            {5, 0x01E487B0, 0x01E49FB0, "Announcer voices 3"},
            {6, 0x01E90700, 0x01E930D0, "Wrestler voices A"},
            {7, 0x01EDCAE0, 0x01EDF4B0, "Wrestler voices B"},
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
    out.profile = DetectProfile(out.gameCode);
    if (!out.profile) {
        error = "Unsupported game code '" + out.gameCode + "'. Version 0.1 supports NWXE and NA2J only.";
        return false;
    }
    return true;
}

bool ParseAkiBanks(LoadedRom& rom, const LabelDatabase* labels, std::string& error) {
    if (!rom.profile) {
        error = "No AKI game profile is selected.";
        return false;
    }
    rom.sounds.clear();

    try {
        for (const auto& bank : rom.profile->banks) {
            if (!HasMagic(rom.z64, bank.controlOffset, kPtrTablesMagic, 15)) {
                error = "Bank " + Hex4(bank.bankId) + " does not contain N64 PtrTablesV2 at ROM 0x" + Hex8(bank.controlOffset) + ".";
                rom.sounds.clear();
                return false;
            }
            const uint32_t count = ReadBe32(rom.z64, bank.controlOffset + 0x20);
            const uint32_t recordTableRelative = ReadBe32(rom.z64, bank.controlOffset + 0x2C);
            if (count == 0 || count > 0x10000) {
                error = "Invalid sound count in bank " + Hex4(bank.bankId) + ".";
                rom.sounds.clear();
                return false;
            }
            const uint64_t pointerTableEnd = static_cast<uint64_t>(bank.controlOffset) + recordTableRelative + static_cast<uint64_t>(count) * 4;
            if (pointerTableEnd > rom.z64.size()) {
                error = "Bank " + Hex4(bank.bankId) + " record table is outside the ROM.";
                rom.sounds.clear();
                return false;
            }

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
        for (auto& sound : rom.sounds) {
            if (sound.label.rate.primaryHz) continue;
            if (sound.bankId == 2) {
                sound.label.rate.primaryHz = 22050;
                sound.label.rate.confidence = RateConfidence::ConfirmedReference;
                sound.label.rate.method = "VPW2 bank 02 reference rate";
            } else if (sound.bankId >= 3 && sound.bankId <= 5) {
                sound.label.rate.primaryHz = 7000;
                sound.label.rate.confidence = RateConfidence::ReferenceEstimate;
                sound.label.rate.method = "VPW2 announcer-bank estimate";
                sound.label.rate.note = "The original reference labels these banks as 7000 Hz with uncertainty.";
            } else if (sound.bankId == 6 || sound.bankId == 7) {
                sound.label.rate.primaryHz = 11025;
                sound.label.rate.confidence = RateConfidence::ConfirmedReference;
                sound.label.rate.method = "VPW2 wrestler-voice bank reference rate";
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
    out << "bank,id,name,rate_hz,confidence,method,alternate_rates,encoded_bytes,decoded_samples,control_record,wave_data,loop_start,loop_end,notes\r\n";
    for (const auto& sound : rom.sounds) {
        std::ostringstream alternates;
        for (size_t i = 0; i < sound.label.rate.alternateHz.size(); ++i) {
            if (i) alternates << ';';
            alternates << sound.label.rate.alternateHz[i];
        }
        out << Hex4(sound.bankId) << ','
            << Hex4(sound.soundId) << ','
            << CsvEscape(sound.label.name) << ',';
        if (sound.label.rate.primaryHz) out << *sound.label.rate.primaryHz;
        out << ',' << CsvEscape(RateConfidenceText(sound.label.rate.confidence))
            << ',' << CsvEscape(sound.label.rate.method)
            << ',' << CsvEscape(alternates.str())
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
