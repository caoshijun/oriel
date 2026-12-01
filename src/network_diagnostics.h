#pragma once
#include "serial_log.h"
#include <WiFi.h>
#include <esp_netif.h>
#include <esp_wifi.h>
#include <esp_heap_caps.h>
#include <esp_netif_net_stack.h>
#include <lwip/netif.h>
#include <lwip/pbuf.h>
namespace networkDiagnostics {
// Frame counters on the station interface, between lwIP and the Wi-Fi driver: they tell
// "nothing is sent", "nothing comes back" and "replies arrive but are not used" apart.
struct Traffic { volatile uint32_t tx, txErrors, txDhcp, rx, rxDhcp, rxArp; volatile int lastTxError; };
static Traffic traffic = {};
static netif_input_fn stackInput = nullptr;
static netif_linkoutput_fn stackOutput = nullptr;
// 1 DHCP to the server (UDP port 67), 2 DHCP to the client (port 68), 3 ARP, 0 anything else.
static int classify(struct pbuf *p){
 uint8_t h[80];
 const int n=pbuf_copy_partial(p,h,sizeof(h),0);
 if(n<24)return 0;
 if(h[12]==0x08&&h[13]==0x06)return 3;
 if(h[12]!=0x08||h[13]!=0x00||h[23]!=17)return 0;
 const int udp=14+(h[14]&0x0f)*4;
 if(udp+4>n)return 0;
 const int port=(h[udp+2]<<8)|h[udp+3];
 return port==67?1:port==68?2:0;
}
static err_t countInput(struct pbuf *p,struct netif *n){
 traffic.rx=traffic.rx+1;
 const int kind=classify(p);
 if(kind==2)traffic.rxDhcp=traffic.rxDhcp+1;else if(kind==3)traffic.rxArp=traffic.rxArp+1;
 return stackInput(p,n);
}
static err_t countOutput(struct netif *n,struct pbuf *p){
 const int kind=classify(p);
 const err_t result=stackOutput(n,p);
 traffic.tx=traffic.tx+1;
 if(kind==1)traffic.txDhcp=traffic.txDhcp+1;
 if(result!=ERR_OK){traffic.txErrors=traffic.txErrors+1;traffic.lastTxError=result;}
 return result;
}
// Puts the counters in place (again, if the interface was restarted). Safe to call often.
inline void watchTraffic(){
 esp_netif_t *handle=esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
 if(!handle)return;
 struct netif *n=static_cast<struct netif *>(esp_netif_get_netif_impl(handle));
 if(!n||!n->input||!n->linkoutput)return;
 if(n->input!=countInput){stackInput=n->input;n->input=countInput;}
 if(n->linkoutput!=countOutput){stackOutput=n->linkoutput;n->linkoutput=countOutput;}
}
inline void resetTraffic(){traffic.tx=traffic.txErrors=traffic.txDhcp=traffic.rx=traffic.rxDhcp=traffic.rxArp=0;traffic.lastTxError=0;}
inline void trafficText(char *out,size_t size){
 snprintf(out,size," tx=%u txdhcp=%u txerr=%u(%d) rx=%u rxdhcp=%u rxarp=%u",unsigned(traffic.tx),unsigned(traffic.txDhcp),unsigned(traffic.txErrors),int(traffic.lastTxError),unsigned(traffic.rx),unsigned(traffic.rxDhcp),unsigned(traffic.rxArp));
}
// True while the station is associated with an access point (with or without an IP address).
inline bool associated(){wifi_ap_record_t ap;return esp_wifi_sta_get_ap_info(&ap)==ESP_OK;}
// Signal, channel and access point of the current association: " rssi=-61 channel=6 bssid=aa:bb:.."
inline void link(char *out,size_t size){
 wifi_ap_record_t ap;
 if(esp_wifi_sta_get_ap_info(&ap)!=ESP_OK){snprintf(out,size," link=none");return;}
 snprintf(out,size," rssi=%d channel=%u bssid=%02x:%02x:%02x:%02x:%02x:%02x",int(ap.rssi),unsigned(ap.primary),ap.bssid[0],ap.bssid[1],ap.bssid[2],ap.bssid[3],ap.bssid[4],ap.bssid[5]);
}
inline void report(const char *stage){
 esp_netif_t *netif=esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
 if(!netif){logOut.printf("WIFI_NET stage=%s netif=missing\n",stage);return;}
 const char *host=nullptr;esp_netif_get_hostname(netif,&host);
 esp_netif_dhcp_status_t state=ESP_NETIF_DHCP_INIT;
 esp_err_t err=esp_netif_dhcpc_get_status(netif,&state);
 const char *dhcp=err!=ESP_OK?"error":state==ESP_NETIF_DHCP_STARTED?"started":state==ESP_NETIF_DHCP_STOPPED?"stopped":"init";
 char radio[64];link(radio,sizeof(radio));
 char frames[96];trafficText(frames,sizeof(frames));
 logOut.printf("WIFI_NET stage=%s hostname=%s dhcp=%s result=%s ip=%s gateway=%s mask=%s%s%s heap=%u largest=%u\n",stage,host?host:"(none)",dhcp,esp_err_to_name(err),WiFi.localIP().toString().c_str(),WiFi.gatewayIP().toString().c_str(),WiFi.subnetMask().toString().c_str(),radio,frames,unsigned(ESP.getFreeHeap()),unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)));
}
// Wi-Fi events arrive on the small (4 KB) event task: they only leave a note here, and the
// report is printed from the main loop by poll().
static volatile uint8_t pending=0;
enum : uint8_t { NOTE_ASSOCIATED=1, NOTE_GOT_IP=2 };
inline void request(uint8_t what){pending|=what;}
inline void poll(){
 static uint32_t watchedAt=0;
 if(uint32_t(millis()-watchedAt)>=500){watchedAt=millis();watchTraffic();}
 const uint8_t what=pending;if(!what)return;
 pending&=uint8_t(~what);
 if(what&NOTE_ASSOCIATED)report("associated");
 if(what&NOTE_GOT_IP)report("got-ip");
}
}
