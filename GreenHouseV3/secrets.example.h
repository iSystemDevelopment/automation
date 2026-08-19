/*
 * GreenHouse V3 — local credentials (DO NOT COMMIT secrets.h)
 *
 * Copy this file to secrets.h and fill in your values.
 * secrets.h is gitignored.
 */

#pragma once

// Blynk IoT — create a fresh template at https://blynk.cloud/
#define BLYNK_TEMPLATE_ID   "TMPLxxxxxxxx"
#define BLYNK_TEMPLATE_NAME "GreenHouse"
#define BLYNK_AUTH_TOKEN    "your_blynk_auth_token_here"

// Station Wi-Fi
#define WIFI_SSID     "your_wifi_ssid"
#define WIFI_PASSWORD "your_wifi_password"

// Optional CallMeBot WhatsApp alerts (https://www.callmebot.com/blog/free-api-whatsapp-messages/)
// Leave both empty to disable outbound WhatsApp messages.
#define WHATSAPP_PHONE   ""
#define WHATSAPP_API_KEY ""
