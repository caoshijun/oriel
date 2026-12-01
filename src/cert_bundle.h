#pragma once
// The CA certificate bundle (certs/x509_crt_bundle, Mozilla roots via certifi) embedded in the
// firmware, in the format WiFiClientSecure::setCACertBundle() takes. Used for the data
// fetches and for HTTPS radio stations.
#include <stdint.h>
#ifdef ORIEL_IDF  // ESP-IDF EMBED_FILES names the symbol after the file only
extern const uint8_t certBundle[] asm("_binary_oriel_crt_bundle_start");
#else
extern const uint8_t certBundle[] asm("_binary_certs_x509_crt_bundle_start");
#endif
