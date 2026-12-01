#include "sound_calibration.h"
#include <Preferences.h>
#include <atomic>
namespace soundCalibration {
static std::atomic<uint32_t> current{pack(DEFAULT_GAIN,DEFAULT_LIMIT)};
uint32_t snapshot(){return current.load(std::memory_order_relaxed);}
void begin(){
 Preferences store;
 if(!store.begin("cyd",true))return;
 uint32_t value=store.getUInt("soundCal",pack(DEFAULT_GAIN,DEFAULT_LIMIT));store.end();
 if(validPacked(value))current.store(value,std::memory_order_relaxed);
}
bool save(int gain,int limit){
 if(!valid(gain,limit))return false;
 const uint32_t value=pack(gain,limit);
 if(value==snapshot())return true;
 Preferences store;if(!store.begin("cyd",false))return false;
 const bool ok=store.putUInt("soundCal",value)==sizeof(value);store.end();
 if(ok)current.store(value,std::memory_order_relaxed);
 return ok;
}
}
