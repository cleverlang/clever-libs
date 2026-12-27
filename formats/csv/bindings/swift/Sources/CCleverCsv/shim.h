#pragma once
// in the repository, in a package of tools/ffi/ship.py, or next to this file
#if __has_include("../../../../include/clever_csv.h")
#include "../../../../include/clever_csv.h"
#elif __has_include("../CCsv/include/clever_csv.h")
#include "../CCsv/include/clever_csv.h"
#else
#include "clever_csv.h"
#endif
