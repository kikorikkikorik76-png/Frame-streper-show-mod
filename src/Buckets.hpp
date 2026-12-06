#pragma once

#include <array>
#include <string>

// Десять групп по размеру окна клика. Границы заданы для 240 кадров в секунду.
namespace buckets {
    constexpr int COUNT = 10;
    constexpr std::array<int, COUNT> LOW = { 1, 2, 6, 13, 25, 49, 73, 97, 119, 143 };
    constexpr std::array<int, COUNT> HIGH = { 1, 5, 12, 24, 48, 72, 96, 118, 142, 240 };

    int scaled(int frames240, int fps);
    // Номер группы для окна в шагах физики (240 в секунду)
    int indexFor(int windowSteps, int fps);
    // Подпись вида "1", "2-5" для выбранной частоты кадров
    std::string label(int index, int fps);
    // Цвет от красного к зелёному
    void color(int index, unsigned char& r, unsigned char& g, unsigned char& b);
    // Частота звука: чем легче клик, тем выше
    double frequency(int index);
}
