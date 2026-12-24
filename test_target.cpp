#include "target.h"
#include <cstdio>
// Explicit checks: assert() would be compiled out in Release (NDEBUG),
// which made these tests pass vacuously in the Windows CI Release build.
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "CHECK failed %s:%d: %s\n", __FILE__, __LINE__, #cond); return 1; } } while (0)
int main(){unsigned char x[32];CHECK(shareTarget(1,x));for(int i=0;i<32;i++)CHECK(x[i]==(i==26||i==27?255:0));CHECK(shareTarget(0.5,x));CHECK(x[26]==254&&x[27]==255&&x[28]==1);CHECK(shareTarget(2,x));CHECK(x[25]==128&&x[26]==255&&x[27]==127);CHECK(!shareTarget(0,x));CHECK(!shareTarget(INFINITY,x));puts("Target tests passed");return 0;}
