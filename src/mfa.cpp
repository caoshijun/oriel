#include "mfa.h"
#include "serial_log.h"
#include "prefs_util.h"
#include "totp.h"
#include <Preferences.h>
#include <esp_system.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>
#include <mbedtls/gcm.h>
#include <mbedtls/platform_util.h>
#include <memory>
#include <new>
#include <ctype.h>
namespace mfa {
static uint8_t salt[16],verifier[32];static bool exists=false,open=false;
static String blob,nonce,token;static uint32_t nonceAt=0,tokenAt=0,activeAt=0,blockedAt=0,blockFor=0;
static unsigned failures=0;static Account accounts[MAX_ACCOUNTS];static int length=0;
static void wipe(void *p,size_t size){mbedtls_platform_zeroize(p,size);}
static String hex(const uint8_t *bytes,size_t size){const char *h="0123456789abcdef";String value;value.reserve(size*2);for(size_t i=0;i<size;++i){value+=h[bytes[i]>>4];value+=h[bytes[i]&15];}return value;}
static bool unhex(const String &text,uint8_t *out,size_t size){
 if(text.length()!=size*2)return false;
 for(size_t i=0;i<size;++i){unsigned value=0;for(int j=0;j<2;++j){char c=text[i*2+j];int n=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;if(n<0)return false;value=(value<<4)|n;}out[i]=value;}return true;
}
static bool equal(const uint8_t *a,const uint8_t *b,size_t size){uint8_t diff=0;for(size_t i=0;i<size;++i)diff|=a[i]^b[i];return diff==0;}
static String randomHex(){uint8_t random[32];esp_fill_random(random,sizeof(random));String value=hex(random,sizeof(random));wipe(random,sizeof(random));return value;}
static size_t hmac(int algorithm,const uint8_t *key,size_t size,const uint8_t *data,size_t count,uint8_t *out){
 const mbedtls_md_type_t types[]={MBEDTLS_MD_SHA1,MBEDTLS_MD_SHA256,MBEDTLS_MD_SHA512};
 if(algorithm<0||algorithm>2)return 0;
 auto info=mbedtls_md_info_from_type(types[algorithm]);if(!info||mbedtls_md_hmac(info,key,size,data,count,out))return 0;
 return mbedtls_md_get_size(info);
}
static bool validEnvelope(JsonObject doc){
 const char *iv=doc["iv"]|"",*cipher=doc["ciphertext"]|"",*tag=doc["tag"]|"";
 if(strlen(iv)!=24||strlen(tag)!=32||strlen(cipher)<4||strlen(cipher)>12000||strlen(cipher)%2)return false;
 for(auto value:{iv,cipher,tag})for(const char *p=value;*p;++p)if(!isxdigit(*p))return false;
 return true;
}
static bool persist(const String &next){
 Preferences p;if(!p.begin("oriel-mfa",false))return false;
 bool ok=p.putString("vault",next)==next.length();p.end();return ok;
}
#include "crypto_selftest.h"
void begin(){
 logOut.println(cryptoSelfTest()?"MFA_CRYPTO_SELFTEST_OK":"MFA_CRYPTO_SELFTEST_FAILED");
 esp_fill_random(salt,sizeof(salt));
 Preferences p;if(!openSaved(p,"oriel-mfa"))return;
 String raw=p.getString("vault","");
 failures=p.getUInt("failures",0);blockFor=p.getUInt("blockFor",0);p.end();
 // A lockout in force before the reboot restarts in full.
 if(blockFor)blockedAt=millis();
 if(raw.isEmpty())return;
 DynamicJsonDocument doc(16000);if(deserializeJson(doc,raw)||!validEnvelope(doc.as<JsonObject>())||
 !unhex(doc["salt"].as<String>(),salt,sizeof(salt))||!unhex(doc["verifier"].as<String>(),verifier,sizeof(verifier)))return;
 blob=raw;exists=true;
}
bool configured(){return exists;}
bool unlocked(){return open;}
void lock(){wipe(accounts,sizeof(accounts));length=0;open=false;}
void reset(){lock();Preferences p;if(p.begin("oriel-mfa",false)){p.clear();p.end();}failures=0;blockFor=0;blob="";exists=false;token="";wipe(verifier,sizeof(verifier));esp_fill_random(salt,sizeof(salt));}
void activity(uint32_t now){activeAt=now;}
void tick(uint32_t now){if(open&&uint32_t(now-activeAt)>=120000)lock();if(token.length()&&uint32_t(now-tokenAt)>=300000)token="";}
int count(){return open?length:0;}
const Account &account(int index){static const Account empty;return open&&index>=0&&index<length?accounts[index]:empty;}
uint32_t retrySeconds(){uint32_t age=millis()-blockedAt;return blockFor>age?(blockFor-age+999)/1000:0;}
// Failure count and lockout survive reboots, so restarting the board cannot reset them.
static void saveFailures(){Preferences p;if(p.begin("oriel-mfa",false)){p.putUInt("failures",failures);p.putUInt("blockFor",blockFor);p.end();}}
static void clearFailures(){if(!failures&&!blockFor)return;failures=0;blockFor=0;saveFailures();}
static void fail(){if(++failures>=5){blockedAt=millis();blockFor=min(300000U,30000U*(1U<<min(3U,(failures-5)/5)));}saveFailures();}
String challenge(){
 nonce=randomHex();nonceAt=millis();DynamicJsonDocument d(512);
 d["configured"]=exists;d["salt"]=hex(salt,sizeof(salt));d["nonce"]=nonce;d["iterations"]=ITERATIONS;d["retrySeconds"]=retrySeconds();
 String result;serializeJson(d,result);return result;
}
String login(const String &proof){
 if(!exists||retrySeconds()||nonce.isEmpty()||uint32_t(millis()-nonceAt)>60000)return "";
 uint8_t expected[32],received[32];hmac(1,verifier,32,(const uint8_t*)nonce.c_str(),nonce.length(),expected);
 bool ok=unhex(proof,received,32)&&equal(expected,received,32);nonce="";wipe(expected,32);wipe(received,32);
 if(!ok){fail();return "";}clearFailures();token=randomHex();tokenAt=millis();return token;
}
void logout(){token="";}
bool authorized(const String &session){
 if(token.length()!=64||uint32_t(millis()-tokenAt)>=300000||session.length()!=64)return false;
 return equal((const uint8_t*)session.c_str(),(const uint8_t*)token.c_str(),64);
}
String encrypted(){
 DynamicJsonDocument d(16000);if(deserializeJson(d,blob))return "{}";
 d.remove("verifier");d["iterations"]=ITERATIONS;String result;serializeJson(d,result);return result;
}
bool setup(JsonObject doc){
 if(exists||!validEnvelope(doc)||doc["salt"].as<String>()!=hex(salt,16))return false;
 uint8_t v[32];
 if(!unhex(doc["verifier"].as<String>(),v,32))return false;
 DynamicJsonDocument d(16000);d["salt"]=hex(salt,16);d["verifier"]=hex(v,32);d["iv"]=doc["iv"];d["ciphertext"]=doc["ciphertext"];d["tag"]=doc["tag"];
 String next;serializeJson(d,next);
 bool ok=persist(next);if(ok){blob=next;memcpy(verifier,v,32);exists=true;lock();}wipe(v,32);return ok;
}
bool store(JsonObject doc){
 if(!exists||!validEnvelope(doc))return false;
 DynamicJsonDocument d(16000);d["salt"]=hex(salt,16);d["verifier"]=hex(verifier,32);
 d["iv"]=doc["iv"];d["ciphertext"]=doc["ciphertext"];d["tag"]=doc["tag"];
 String next;serializeJson(d,next);if(!persist(next))return false;blob=next;lock();return true;
}
bool unlockPin(const char *pin){
 lock();if(!exists||retrySeconds()||!pin||strlen(pin)!=6)return false;
 for(const char *p=pin;*p;++p)if(*p<'0'||*p>'9')return false;
 uint8_t key[32]={},check[32]={};
 mbedtls_md_context_t context;mbedtls_md_init(&context);auto info=mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
 int error=mbedtls_md_setup(&context,info,1);
 if(!error)error=mbedtls_pkcs5_pbkdf2_hmac(&context,(const uint8_t*)pin,6,salt,16,ITERATIONS,32,key);
 mbedtls_md_free(&context);
 const char *label="Oriel MFA management v1";hmac(1,key,32,(const uint8_t*)label,strlen(label),check);
 if(error||!equal(check,verifier,32)){wipe(key,32);wipe(check,32);fail();return false;}
 wipe(check,32);DynamicJsonDocument d(16000);
 if(deserializeJson(d,blob)){wipe(key,32);return false;}
 String cipher=d["ciphertext"].as<String>();size_t size=cipher.length()/2;
 std::unique_ptr<uint8_t[]> input(new(std::nothrow) uint8_t[size]),plain(new(std::nothrow) uint8_t[size+1]);uint8_t iv[12],tag[16];
 if(!input||!plain||!unhex(cipher,input.get(),size)||!unhex(d["iv"].as<String>(),iv,12)||!unhex(d["tag"].as<String>(),tag,16)){wipe(key,32);return false;}
 struct PlainGuard{uint8_t *p;size_t n;~PlainGuard(){wipe(p,n);}} guard{plain.get(),size+1};
 mbedtls_gcm_context gcm;mbedtls_gcm_init(&gcm);error=mbedtls_gcm_setkey(&gcm,MBEDTLS_CIPHER_ID_AES,key,256);
 if(!error)error=mbedtls_gcm_auth_decrypt(&gcm,size,iv,12,nullptr,0,tag,16,input.get(),plain.get());
 mbedtls_gcm_free(&gcm);wipe(key,32);
 if(error){wipe(plain.get(),size+1);return false;}plain[size]=0;
 DynamicJsonDocument data(12000);error=deserializeJson(data,(char*)plain.get(),size)?1:0;
 JsonArray list=data["accounts"].as<JsonArray>();
 if(error||list.isNull()||list.size()>MAX_ACCOUNTS){lock();return false;}
 for(JsonObject entry:list){
  auto &a=accounts[length];
  const char *issuer=entry["issuer"]|"",*name=entry["name"]|"",*algorithm=entry["algorithm"]|"SHA1";
  if(!*name||strlen(issuer)>=sizeof(a.issuer)||strlen(name)>=sizeof(a.name)){lock();return false;}
  strlcpy(a.issuer,issuer,sizeof(a.issuer));strlcpy(a.name,name,sizeof(a.name));
  size_t n;if(!totp::base32(entry["secret"]|"",a.secret,sizeof(a.secret),n)){lock();return false;}a.length=n;
  a.digits=entry["digits"]|6;a.period=entry["period"]|30;
  a.algorithm=!strcmp(algorithm,"SHA1")?0:!strcmp(algorithm,"SHA256")?1:!strcmp(algorithm,"SHA512")?2:255;
  if((a.digits!=6&&a.digits!=8)||(a.period!=30&&a.period!=60)||a.algorithm>2){lock();return false;}
  ++length;
 }
 clearFailures();open=true;activeAt=millis();return true;
}
bool otp(int index,time_t now,char *out){
 if(!open||index<0||index>=length||now<1577836800)return false;
 auto &a=accounts[index];return totp::code(a.secret,a.length,uint64_t(now),a.period,a.digits,a.algorithm,hmac,out);
}
}
