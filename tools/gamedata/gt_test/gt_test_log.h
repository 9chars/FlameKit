// game_layout.cpp's log in the Linux test: printf
#pragma once
#include <cstdio>
namespace fklog { enum Level { kError = 0, kWarn = 1, kInfo = 2, kDebug = 3 }; }
#define FK_LOG(level, ...) (printf("[%d] ", int(level)), printf(__VA_ARGS__), printf("\n"))
