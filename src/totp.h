#pragma once
#include <stdint.h>
#include <stddef.h>
#include <cstring>
namespace totp {
inline bool base32(const char *text,uint8_t *out,size_t capacity,size_t &length){
 length=0;unsigned symbols=0;uint32_t buffer=0;int bits=0;bool padding=false;
 if(!text||!*text)return false;
 for(const char *p=text;*p;++p){
  char c=*p;if(c==' '||c=='-')continue;
  if(c=='='){padding=true;continue;}if(padding)return false;
  if(c>='a'&&c<='z')c-=32;
  int v=c>='A'&&c<='Z'?c-'A':c>='2'&&c<='7'?c-'2'+26:-1;
  if(v<0)return false;
  ++symbols;buffer=(buffer<<5)|v;bits+=5;
  if(bits>=8){bits-=8;if(length>=capacity)return false;out[length++]=(buffer>>bits)&255;}
 }
 unsigned remainder=symbols%8;return (remainder==0||remainder==2||remainder==4||remainder==5||remainder==7) && length>=10 && (!bits || (buffer&((1U<<bits)-1))==0);
}
template<class Hmac>
inline bool code(const uint8_t *key,size_t size,uint64_t timestamp,int period,int digits,int algorithm,Hmac hmac,char *output){
 if((period!=30&&period!=60)||(digits!=6&&digits!=8))return false;
 uint64_t count=timestamp/period;uint8_t message[8],hash[64];
 for(int i=7;i>=0;--i){message[i]=count&255;count>>=8;}
 size_t length=hmac(algorithm,key,size,message,8,hash);
 if(length<20)return false;
 int offset=hash[length-1]&15;if(offset+4>int(length))return false;
 uint32_t binary=(uint32_t(hash[offset]&127)<<24)|(uint32_t(hash[offset+1])<<16)|(uint32_t(hash[offset+2])<<8)|hash[offset+3];
 uint32_t mod=digits==6?1000000:100000000;binary%=mod;
 output[digits]=0;for(int i=digits-1;i>=0;--i){output[i]='0'+binary%10;binary/=10;}
 return true;
}
}
