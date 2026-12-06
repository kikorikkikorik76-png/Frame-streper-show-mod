#include "Buckets.hpp"

#include <algorithm>
#include <cmath>

namespace buckets {
    int scaled(int frames240, int fps) {
        return std::max(1, static_cast<int>(std::lround(frames240 * static_cast<double>(fps) / 240.0)));
    }

    int indexFor(int windowSteps, int fps) {
        int frames = scaled(std::max(1, windowSteps), fps);
        for (int i = 0; i < COUNT; i++) {
            if (frames <= scaled(HIGH[i], fps)) return i;
        }
        return COUNT - 1;
    }

    std::string label(int index, int fps) {
        index = std::clamp(index, 0, COUNT - 1);
        int low = scaled(LOW[index], fps);
        int high = scaled(HIGH[index], fps);
        // На больших частотах границы могут слипнуться
        if (index > 0) low = std::max(low, scaled(HIGH[index - 1], fps) + 1);
        if (low >= high) return std::to_string(high);
        return std::to_string(low) + "-" + std::to_string(high);
    }

    void color(int index, unsigned char& r, unsigned char& g, unsigned char& b) {
        // Оттенок от 0 (красный) до 120 (зелёный)
        double hue = std::clamp(index, 0, COUNT - 1) / static_cast<double>(COUNT - 1) * 120.0;
        double x = 1.0 - std::abs(std::fmod(hue / 60.0, 2.0) - 1.0);
        double rr = 0, gg = 0;
        if (hue < 60.0) { rr = 1.0; gg = x; }
        else { rr = x; gg = 1.0; }
        r = static_cast<unsigned char>(std::lround((0.25 + 0.75 * rr) * 255));
        g = static_cast<unsigned char>(std::lround((0.25 + 0.75 * gg) * 255));
        b = static_cast<unsigned char>(std::lround(0.25 * 255));
    }

    double frequency(int index) {
        // От 220 Гц для самых трудных до 1760 Гц для самых лёгких, по октавам
        double t = std::clamp(index, 0, COUNT - 1) / static_cast<double>(COUNT - 1);
        return 220.0 * std::pow(2.0, 3.0 * t);
    }
}
