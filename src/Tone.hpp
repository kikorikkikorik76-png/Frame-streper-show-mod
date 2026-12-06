#pragma once

#include <string>

namespace tone {
    // Путь к WAV для группы, файл создаётся при первом запросе
    std::string path(int index);
}
