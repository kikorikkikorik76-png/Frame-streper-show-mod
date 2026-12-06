#include "Tone.hpp"
#include "Buckets.hpp"

#include <Geode/Geode.hpp>
#include <Geode/utils/file.hpp>

#include <cmath>
#include <cstdint>
#include <string>
#include <map>
#include <vector>

using namespace geode::prelude;

namespace tone {
    std::string path(int index) {
        static std::map<int, std::string> cache;
        auto found = cache.find(index);
        if (found != cache.end()) return found->second;

        auto dir = Mod::get()->getSaveDir().join("tones");
        (void)file::createDirectoryAll(dir);
        auto target = dir.join(fmt::format("tone{}.wav", index));

        constexpr int RATE = 22050;
        double seconds = 0.11;
        int count = static_cast<int>(RATE * seconds);
        double freq = buckets::frequency(index);

        std::vector<std::uint8_t> bytes;
        auto put16 = [&](std::uint16_t v) { bytes.push_back(v & 0xFF); bytes.push_back(v >> 8); };
        auto put32 = [&](std::uint32_t v) { put16(v & 0xFFFF); put16(static_cast<std::uint16_t>(v >> 16)); };
        auto putTag = [&](char const* tag) { for (int i = 0; i < 4; i++) bytes.push_back(static_cast<std::uint8_t>(tag[i])); };

        std::uint32_t dataSize = static_cast<std::uint32_t>(count * 2);
        putTag("RIFF");
        put32(36 + dataSize);
        putTag("WAVE");
        putTag("fmt ");
        put32(16);
        put16(1);
        put16(1);
        put32(RATE);
        put32(RATE * 2);
        put16(2);
        put16(16);
        putTag("data");
        put32(dataSize);
        for (int i = 0; i < count; i++) {
            double t = static_cast<double>(i) / RATE;
            // Быстрое нарастание и плавное затухание, чтобы не щёлкало
            double attack = std::min(1.0, i / 120.0);
            double decay = std::pow(1.0 - static_cast<double>(i) / count, 1.6);
            auto sample = static_cast<std::int16_t>(std::sin(2.0 * 3.14159265358979 * freq * t) * attack * decay * 26000.0);
            put16(static_cast<std::uint16_t>(sample));
        }

        if (file::writeBinary(target, bytes).isErr()) return {};
        auto result = target.string();
        cache[index] = result;
        return result;
    }
}
