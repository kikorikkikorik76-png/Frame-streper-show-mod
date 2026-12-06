#include "Tone.hpp"
#include "Buckets.hpp"

#include <Geode/Geode.hpp>

#include <cmath>
#include <cstdint>
#include <fstream>
#include <vector>

using namespace geode::prelude;

namespace {
    void put16(std::ofstream& out, std::uint16_t v) { out.write(reinterpret_cast<char*>(&v), 2); }
    void put32(std::ofstream& out, std::uint32_t v) { out.write(reinterpret_cast<char*>(&v), 4); }
}

namespace tone {
    std::string path(int index) {
        auto dir = Mod::get()->getSaveDir() / "tones";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        auto file = dir / fmt::format("tone{}.wav", index);
        if (std::filesystem::exists(file, ec)) return file.string();

        constexpr int RATE = 22050;
        double seconds = 0.11;
        int count = static_cast<int>(RATE * seconds);
        double freq = buckets::frequency(index);
        std::vector<std::int16_t> samples(static_cast<size_t>(count));
        for (int i = 0; i < count; i++) {
            double t = static_cast<double>(i) / RATE;
            // Быстрое нарастание и плавное затухание, чтобы не щёлкало
            double attack = std::min(1.0, i / 120.0);
            double decay = std::pow(1.0 - static_cast<double>(i) / count, 1.6);
            samples[static_cast<size_t>(i)] = static_cast<std::int16_t>(
                std::sin(2.0 * 3.14159265358979 * freq * t) * attack * decay * 26000.0
            );
        }

        std::ofstream out(file, std::ios::binary);
        if (!out) return {};
        std::uint32_t dataSize = static_cast<std::uint32_t>(samples.size() * 2);
        out.write("RIFF", 4);
        put32(out, 36 + dataSize);
        out.write("WAVEfmt ", 8);
        put32(out, 16);
        put16(out, 1);
        put16(out, 1);
        put32(out, RATE);
        put32(out, RATE * 2);
        put16(out, 2);
        put16(out, 16);
        out.write("data", 4);
        put32(out, dataSize);
        out.write(reinterpret_cast<char const*>(samples.data()), dataSize);
        return file.string();
    }
}
