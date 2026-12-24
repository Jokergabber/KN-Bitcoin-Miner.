#include "thermal.h"
#include <cassert>
#include <limits>
int main(){assert(thermalSafe(65,80,true));assert(!thermalSafe(80,80,true));assert(!thermalSafe(65,80,false));assert(!thermalSafe(-1,80,true));assert(!thermalSafe(std::numeric_limits<double>::quiet_NaN(),80,true));}
