#pragma once
#include <openssl/bn.h>
#include <cmath>
#include <cstdint>
#include <memory>
inline bool shareTarget(double d,unsigned char* out){
 if(!std::isfinite(d)||d<=0)return false;
 using P=std::unique_ptr<BIGNUM,decltype(&BN_free)>;
 P a(BN_new(),BN_free),b(BN_new(),BN_free),q(BN_new(),BN_free); std::unique_ptr<BN_CTX,decltype(&BN_CTX_free)> c(BN_CTX_new(),BN_CTX_free);
 if(!a||!b||!q||!c)return false;
 int e; double f=std::frexp(d,&e); auto m=static_cast<uint64_t>(std::ldexp(f,53)); unsigned char bytes[8]; for(int i=0;i<8;i++)bytes[7-i]=static_cast<unsigned char>(m>>(8*i));
 if(!BN_set_word(a.get(),65535)||!BN_lshift(a.get(),a.get(),208)||!BN_bin2bn(bytes,8,b.get()))return false;
 if(e<53){if(!BN_lshift(a.get(),a.get(),53-e))return false;}else if(!BN_lshift(b.get(),b.get(),e-53))return false;
 if(!BN_div(q.get(),nullptr,a.get(),b.get(),c.get()))return false;
 if(BN_num_bits(q.get())>256){for(int i=0;i<32;i++)out[i]=255;return true;}
 return BN_bn2lebinpad(q.get(),out,32)==32;
}
