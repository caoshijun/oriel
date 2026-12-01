#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
namespace mfa {
constexpr int MAX_ACCOUNTS=10;
constexpr int ITERATIONS=20000;
struct Account {char issuer[64]={},name[80]={};uint8_t secret[80]={},length=0,digits=6,algorithm=0;uint16_t period=30;};
void begin();
bool configured();
bool unlocked();
void lock();
void activity(uint32_t now);
void tick(uint32_t now);
int count();
const Account &account(int index);
bool otp(int index,time_t now,char *output);
bool unlockPin(const char *pin);
String challenge();
String login(const String &proof);
void logout();
bool authorized(const String &session);
String encrypted();
bool setup(JsonObject doc);
bool store(JsonObject doc);
void reset();
uint32_t retrySeconds();
}
