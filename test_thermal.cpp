#include "thermal.h"
#include <limits>
#include <cstdio>
// Explicit checks: assert() would be compiled out in Release (NDEBUG),
// which made these tests pass vacuously in the Windows CI Release build.
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "CHECK failed %s:%d: %s\n", __FILE__, __LINE__, #cond); return 1; } } while (0)
int main(){CHECK(thermalSafe(65,80,true));CHECK(!thermalSafe(80,80,true));CHECK(!thermalSafe(65,80,false));CHECK(!thermalSafe(-1,80,true));CHECK(!thermalSafe(std::numeric_limits<double>::quiet_NaN(),80,true));CHECK(!thermalSafe(65,std::numeric_limits<double>::quiet_NaN(),true));CHECK(!thermalSafe(121,200,true));puts("Thermal tests passed");return 0;}
