#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "RE/Starfield.h"
#include "SFSE/SFSE.h"

#ifndef NOGDI
#define NOGDI
#endif
#include <Windows.h>
#include <Psapi.h>
#include <ShlObj.h>
#ifdef ERROR
#undef ERROR
#endif
