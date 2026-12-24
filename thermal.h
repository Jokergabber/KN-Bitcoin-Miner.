#pragma once
#include <cmath>
inline bool thermalSafe(double temp, double limit, bool fresh){return fresh && std::isfinite(temp) && temp>=0 && temp<=120 && temp<limit;}
