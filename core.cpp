#include <openssl/evp.h>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <memory>
#ifdef _WIN32
#define API extern "C" __declspec(dllexport)
#else
#define API extern "C" __attribute__((visibility("default")))
#endif
API uint32_t scan(const unsigned char* header,const unsigned char* target,uint32_t start,uint32_t count,uint32_t* out,uint32_t capacity){
 if(!header||!target||(!out&&capacity!=0)||count==0)return 0;
 unsigned char block[80], a[32], b[32]; std::memcpy(block,header,76); uint32_t found=0;
 using Context=std::unique_ptr<EVP_MD_CTX,decltype(&EVP_MD_CTX_free)>;
 Context base(EVP_MD_CTX_new(),EVP_MD_CTX_free),ctx(EVP_MD_CTX_new(),EVP_MD_CTX_free);
 if(!base||!ctx||EVP_DigestInit_ex(base.get(),EVP_sha256(),nullptr)!=1||
    EVP_DigestUpdate(base.get(),block,76)!=1)return 0;
 const uint64_t available=uint64_t(UINT32_MAX)-start+1;
 const uint64_t scanCount=std::min<uint64_t>(count,available);
 for(uint64_t i=0;i<scanCount;++i){uint32_t n=start+static_cast<uint32_t>(i); for(int j=0;j<4;++j)block[76+j]=static_cast<unsigned char>(n>>(8*j));
 unsigned int digestSize=0;
 if(EVP_MD_CTX_copy_ex(ctx.get(),base.get())!=1||
    EVP_DigestUpdate(ctx.get(),block+76,4)!=1||
    EVP_DigestFinal_ex(ctx.get(),a,&digestSize)!=1||digestSize!=32||
    EVP_Digest(a,32,b,&digestSize,EVP_sha256(),nullptr)!=1||digestSize!=32)return found;
 int cmp=0; for(int j=0;j<32;++j){const unsigned char targetByte=target[31-j];if(b[j]!=targetByte){cmp=b[j]<targetByte?-1:1;break;}}
 if(cmp<=0){if(found<capacity)out[found]=n;++found;}
 } return found;
}
