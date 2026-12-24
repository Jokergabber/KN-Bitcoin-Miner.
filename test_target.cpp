#include "target.h"
#include <cassert>
#include <cstdio>
int main(){unsigned char x[32];assert(shareTarget(1,x));for(int i=0;i<32;i++)assert(x[i]==(i==26||i==27?255:0));assert(shareTarget(0.5,x));assert(x[26]==254&&x[27]==255&&x[28]==1);assert(shareTarget(2,x));assert(x[25]==128&&x[26]==255&&x[27]==127);assert(!shareTarget(0,x));assert(!shareTarget(INFINITY,x));puts("Target tests passed");}
