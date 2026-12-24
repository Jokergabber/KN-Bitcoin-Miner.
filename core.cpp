#include <openssl/sha.h>
#include <cstdint>
#include <cstring>
#include <algorithm>
#ifdef _WIN32
#define API extern "C" __declspec(dllexport)
#else
#define API extern "C" __attribute__((visibility("default")))
#endif
API uint32_t scan(const unsigned char* header,const unsigned char* target,uint32_t start,uint32_t count,uint32_t* out,uint32_t capacity){
 unsigned char block[80], a[32], b[32]; std::memcpy(block,header,76); uint32_t found=0;
 SHA256_CTX base; SHA256_Init(&base); SHA256_Update(&base,block,76);
 for(uint64_t i=0;i<count;++i){uint32_t n=start+static_cast<uint32_t>(i); for(int j=0;j<4;++j)block[76+j]=static_cast<unsigned char>(n>>(8*j));
 SHA256_CTX ctx=base; SHA256_Update(&ctx,block+76,4); SHA256_Final(a,&ctx); SHA256(a,32,b);
 int cmp=0; for(int j=31;j>=0;--j){if(b[j]!=target[j]){cmp=b[j]<target[j]?-1:1;break;}}
 if(cmp<=0){if(found<capacity)out[found]=n;++found;}
 } return found;
}
