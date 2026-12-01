#pragma once
#include "mfa.h"
#include "settings_api.h"
inline void mfaRoutes(WebServer &web){
 web.on("/api/mfa/status",HTTP_GET,[&web]{
  web.sendHeader("Cache-Control","no-store");
  web.send(200,"application/json",String("{\"configured\":")+(mfa::configured()?"true":"false")+",\"maxAccounts\":10}");
 });
 web.on("/api/mfa/challenge",HTTP_GET,[&web]{web.sendHeader("Cache-Control","no-store");web.send(200,"application/json",mfa::challenge());});
 web.on("/api/mfa/login",HTTP_POST,[&web]{
  DynamicJsonDocument doc(512);if(!jsonRequest(web,doc))return;
  String token=mfa::login(doc["proof"]|"");
  if(token.isEmpty()){apiError(web,403,"MFA authentication failed");return;}
  web.sendHeader("Cache-Control","no-store");
  web.send(200,"application/json",String("{\"session\":\"")+token+"\",\"expiresIn\":300}");
 });
 web.on("/api/mfa/vault",HTTP_GET,[&web]{
  if(!mfa::authorized(web.header("X-MFA-Session"))){apiError(web,401,"MFA authentication required");return;}
  web.sendHeader("Cache-Control","no-store");web.send(200,"application/json",mfa::encrypted());
 });
 auto write=[&web](bool first){
  if(!web.header("Content-Type").startsWith("application/json")){apiError(web,415,"JSON required");return;}
  String origin=web.header("Origin");
  if(!controlOriginAllowed(origin, web.hostHeader())){apiError(web,403,"Origin rejected");return;}
  if(!first&&!mfa::authorized(web.header("X-MFA-Session"))){apiError(web,401,"MFA authentication required");return;}
  String raw=web.arg("plain");DynamicJsonDocument doc(16000);
  if(raw.length()>16000||deserializeJson(doc,raw)||!doc.is<JsonObject>()){apiError(web,400,"Invalid encrypted vault");return;}
  bool ok=first?mfa::setup(doc.as<JsonObject>()):mfa::store(doc.as<JsonObject>());
  if(!ok){apiError(web,400,"Unable to store vault");return;}
  web.send(200,"application/json","{\"saved\":true}");
 };
 web.on("/api/mfa/setup",HTTP_POST,[write]{write(true);});
 web.on("/api/mfa/vault",HTTP_POST,[write]{write(false);});
 web.on("/api/mfa/vault",HTTP_DELETE,[&web]{
  if(!mfa::authorized(web.header("X-MFA-Session"))){apiError(web,401,"MFA authentication required");return;}
  mfa::reset();web.send(200,"application/json","{\"cleared\":true}");
 });
 web.on("/api/mfa/logout",HTTP_POST,[&web]{
  if(mfa::authorized(web.header("X-MFA-Session")))mfa::logout();
  web.send(200,"application/json","{\"locked\":true}");
 });
}
