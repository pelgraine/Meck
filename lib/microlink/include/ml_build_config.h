#pragma once
// MicroLink's settings. In an ESP-IDF project these come from menuconfig (see
// Kconfig in this folder for what each one does). PlatformIO's Arduino builds have
// no menuconfig, so library.json puts this file in front of every MicroLink source.
//
// Anything a board needs to differ in can be set with -D in its build_flags.

#ifndef CONFIG_ML_MAX_PEERS
#define CONFIG_ML_MAX_PEERS 16
#endif
#ifndef CONFIG_ML_DERP_VERIFY_CERT
#define CONFIG_ML_DERP_VERIFY_CERT 1
#endif
#ifndef CONFIG_ML_DERP_REGION
#define CONFIG_ML_DERP_REGION 9
#endif
#ifndef CONFIG_ML_PRIORITY_PEER_IP
#define CONFIG_ML_PRIORITY_PEER_IP ""
#endif
#ifndef CONFIG_ML_NVS_MAX_PEERS
#define CONFIG_ML_NVS_MAX_PEERS 16
#endif
#ifndef CONFIG_ML_H2_BUFFER_SIZE_KB
#define CONFIG_ML_H2_BUFFER_SIZE_KB 512
#endif
#ifndef CONFIG_ML_JSON_BUFFER_SIZE_KB
#define CONFIG_ML_JSON_BUFFER_SIZE_KB 512
#endif
#ifndef CONFIG_ML_PACKET_FILTER_ENFORCE
#define CONFIG_ML_PACKET_FILTER_ENFORCE 1
#endif
#ifndef CONFIG_ML_FILTER_MAX_ENTRIES
#define CONFIG_ML_FILTER_MAX_ENTRIES 4096
#endif
#ifndef CONFIG_ML_UDP_RX_TASK_PRIO
#define CONFIG_ML_UDP_RX_TASK_PRIO 7
#endif
#ifndef CONFIG_ML_STOP_TIMEOUT_MS
#define CONFIG_ML_STOP_TIMEOUT_MS 30000
#endif
#ifndef CONFIG_ML_LOG_LEVEL_DEFAULT
#define CONFIG_ML_LOG_LEVEL_DEFAULT 1
#endif
#ifndef CONFIG_ML_LOG_LEVEL
#define CONFIG_ML_LOG_LEVEL 3
#endif
#ifndef CONFIG_ML_ENABLE_CELLULAR
#define CONFIG_ML_ENABLE_CELLULAR 1
#endif
#ifndef CONFIG_ML_BOARD_CUSTOM
#define CONFIG_ML_BOARD_CUSTOM 1
#endif
#ifndef CONFIG_ML_CELLULAR_TX_PIN
#define CONFIG_ML_CELLULAR_TX_PIN 10
#endif
#ifndef CONFIG_ML_CELLULAR_REG_TIMEOUT_S
#define CONFIG_ML_CELLULAR_REG_TIMEOUT_S 180
#endif
#ifndef CONFIG_ML_CELLULAR_FAST_BAUD
#define CONFIG_ML_CELLULAR_FAST_BAUD 0
#endif
#ifndef CONFIG_ML_CELLULAR_RX_PIN
#define CONFIG_ML_CELLULAR_RX_PIN 11
#endif
#ifndef CONFIG_ML_CELLULAR_PWRKEY_PIN
#define CONFIG_ML_CELLULAR_PWRKEY_PIN -1
#endif
#ifndef CONFIG_ML_CELLULAR_DTR_PIN
#define CONFIG_ML_CELLULAR_DTR_PIN 8
#endif
#ifndef CONFIG_ML_CELLULAR_APN
#define CONFIG_ML_CELLULAR_APN ""
#endif
#ifndef CONFIG_ML_CELLULAR_SIM_PIN
#define CONFIG_ML_CELLULAR_SIM_PIN ""
#endif
#ifndef CONFIG_ML_CELLULAR_PPP_USER
#define CONFIG_ML_CELLULAR_PPP_USER ""
#endif
#ifndef CONFIG_ML_CELLULAR_PPP_PASS
#define CONFIG_ML_CELLULAR_PPP_PASS ""
#endif
#ifndef CONFIG_ML_CELLULAR_DATA_AUTO
#define CONFIG_ML_CELLULAR_DATA_AUTO 1
#endif
#ifndef CONFIG_ML_WIFI_SSID
#define CONFIG_ML_WIFI_SSID ""
#endif
#ifndef CONFIG_ML_WIFI_PASSWORD
#define CONFIG_ML_WIFI_PASSWORD ""
#endif
#ifndef CONFIG_ML_TAILSCALE_AUTH_KEY
#define CONFIG_ML_TAILSCALE_AUTH_KEY ""
#endif
#ifndef CONFIG_ML_DEVICE_NAME
#define CONFIG_ML_DEVICE_NAME ""
#endif
#ifndef CONFIG_ML_CTRL_HOST
#define CONFIG_ML_CTRL_HOST "controlplane.tailscale.com"
#endif
#ifndef CONFIG_ML_CTRL_NOISE_PUBKEY_HEX
#define CONFIG_ML_CTRL_NOISE_PUBKEY_HEX ""
#endif
