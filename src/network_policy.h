#pragma once
#include <cstddef>
namespace networkPolicy {
// Arduino-ESP32 2.0.17 stores the station hostname in a 32-byte buffer.
constexpr size_t maxHostname=31;
inline bool validHostname(const char *s){
 if(!s||!*s)return false;
 size_t n=0;
 for(;s[n];++n){char c=s[n];if(n>=maxHostname||!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'))return false;}
 return s[0]!='-'&&s[n-1]!='-';
}
}
