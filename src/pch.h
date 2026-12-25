#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "RE/Starfield.h"
#include "SFSE/SFSE.h"

#ifndef NOGDI
#define NOGDI
#endif
#include <Windows.h>
#ifdef ERROR
#undef ERROR
#endif
