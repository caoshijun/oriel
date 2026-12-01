#pragma once
#include <stdint.h>
namespace soundCalibration {
constexpr int DEFAULT_GAIN=200, DEFAULT_LIMIT=100;
inline bool valid(int gain,int limit){return gain>=25 && gain<=300 && gain%5==0 && limit>=10 && limit<=100;}
inline uint32_t pack(int gain,int limit){return 0x22000000u | (uint32_t(limit)<<16) | uint32_t(gain);}
inline bool validPacked(uint32_t value){return (value>>24)==0x22 && valid(value&65535,(value>>16)&255);}
inline int gainQ8(int volume,int gain){return (volume*gain*256+5000)/10000;}
inline int32_t capSample(int32_t sample,int limit){return sample*limit/100;}
void begin();
uint32_t snapshot();
bool save(int gain,int limit);
inline int gainPercent(){return snapshot()&65535;}
inline int outputLimit(){return (snapshot()>>16)&255;}
}
