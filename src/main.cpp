#include <Arduino.h>
#include <WiFiS3.h>
#include <WiFiUdp.h>
#include <ArduinoGraphics.h>
#include <Wire.h>
#include <Adafruit_GFX.h>     // Core graphics library
#include <Adafruit_SSD1306.h> // OLED driver
// #include <ArduinoMDNS.h>
#include "Arduino_LED_Matrix.h" // Include the LED_Matrix library
#include "limits.h"
#include "animations.h"
#include "main.h"
#include "parseHelpers.h"
#include "timeHelpers.h"
#include "displayHelpers.h"
#include "secrets.h"
#include <RTC.h> // UNO R4 built-in RTC
#include <r_rtc.h>

extern rtc_cfg_t rtc_cfg;
extern rtc_instance_ctrl_t rtc_ctrl;

//--------------------------------------------------
// CONFIGURATION
//--------------------------------------------------
#define MAX_REQUEST_LINE 256
#define MAX_STATE_LEN 16
#define MAX_RSSI_LEN 8
#define MAX_VDATA_LEN 16
#define MAX_METHOD_LEN 16
#define MAX_URI_LEN 128

//--------------------------------------------------
// SSD1306 Configuration
#define SCREEN_WIDTH 128 // OLED display width, in pixels
#define SCREEN_HEIGHT 64 // OLED display height, in pixels

// Declaration for an SSD1306 display connected to I2C (SDA, SCL pins)
// The pins for I2C are defined by the Wire-library.
// On an arduino UNO:       A4(SDA), A5(SCL)
// On an arduino MEGA 2560: 20(SDA), 21(SCL)
// On an arduino LEONARDO:   2(SDA),  3(SCL), ...
#define OLED_RESET -1       // Reset pin # (or -1 if sharing Arduino reset pin)
#define SCREEN_ADDRESS 0x3C ///< See datasheet for Address; 0x3D for 128x64, 0x3C for 128x32
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);

//--------------------------------------------------
// SEE secrets.h for your network credentials...
//
// const char *sta_ssid = "**********";
// const char *sta_pass = "**********";
// const char *ap_ssid = "**********";
// const char *ap_pass = "**********";
//--------------------------------------------------

const int WIFI_MODE_TEST_PIN = 7; // Pin that will set the level
const int WIFI_MODE_PIN = 8;
const int SPEAKER_PIN = 11;

const int DHCP_COMPLETE_ATTEMPTS = 200;
const int DHCP_COMPLETE_DELAY_MS = 50;
const int WIFI_CONNECT_ATTEMPTS = 200;
const int WIFI_CONNECT_DELAY_MS = 50;

//--------------------------------------------------
// RTC and NTP related contstants
const unsigned long RTC_SYNC_EVENT_QUIET_PERIOD_MS = 2UL * 60UL * 1000UL; // Wait 2 minutes (120 seconds) after a status, alert, or timeout.
const unsigned long SYNC_INTERVAL_MS = 123UL * 60UL * 1000UL; // 123-minute RTC refesh/drift-test interval.
const unsigned long RTC_SYNC_RETRY_INTERVAL_MS = 1UL * 60UL * 1000UL; // Deferred RTC sync retry interval.
const uint32_t RTC_LOCO_FREQ_COMPARE_VALUE = 260U; // Calibrated from about 69.9 seconds/hour of RTC gain.

const unsigned long DISPLAY_UPDATE_INTERVAL_MS = 10UL * 1000UL;
const unsigned long NETWORK_CHECK_INTERVAL_MS = 10000UL;
const unsigned long SERVER_FAILURE_WIFI_RESET_INTERVAL_MS = 60000UL;
const unsigned long HEARTBEAT_TIMEOUT_MS = 15UL * 60UL * 1000UL; // 15 minutes

//--------------------------------------------------
// Alert Tone/Chirp constants
const unsigned long ALERT_TONE_MS = 60000UL;                // 60 sec
const unsigned long TIMEOUT_TONE_DURATION_MS  = 60000UL;    // 60 sec
const unsigned long CHIRP_MS = 500UL;                  // 500 ms
const unsigned int TONE_A3 = 220;
const unsigned int TONE_A4 = 440;
const unsigned int TONE_A5 = 880;
const unsigned int TONE_A6 = 1760;

const char *REASON_PHRASE_200_OK = "OK";
const char *REASON_PHRASE_400_BadRequest = "Bad Request";
const char *REASON_PHRASE_405_MethodNotAllowed = "Method Not Allowed";
const char *REASON_PHRASE_408_RequestTimeout = "Request Timeout";
const char *REASON_PHRASE_414_URITooLong = "URI Too Long";
const char *REASON_PHRASE_500_InternalServerError = "Internal Server Error";
const char *REASON_PHRASE_404_NotFound = "Not Found";

const int RESPONSE_CODE_200 = 200;
const int RESPONSE_CODE_400 = 400;
const int RESPONSE_CODE_405 = 405;
const int RESPONSE_CODE_408 = 408;
const int RESPONSE_CODE_414 = 414;
const int RESPONSE_CODE_500 = 500;
const int RESPONSE_CODE_404 = 404;

const float FULL_VOLTAGE = 12.5F;
const float CUTOFF_VOLTAGE = 10.5F;

#define CONSTR_MIN_MAX(v, min, max) ((v) < (min) ? (min) : ((v) > (max) ? (max) : (v)))
#define VOLTAGE_PCT(v, maxV, minV) (CONSTR_MIN_MAX((int)(round((v - minV) * 100.0F / (maxV - minV))), 0, 100))

//--------------------------------------------------
// GLOBALS
//--------------------------------------------------

ArduinoLEDMatrix g_matrix;
WiFiUDP g_udp;  // UDP datagram socket
WiFiServer g_server(80);

CurrentState g_last_reported_trap_state = NONE;
unsigned long g_last_network_check_time = 0;

IPAddress g_local_ip_addr = IPAddress(0, 0, 0, 0);
bool g_use_AP_mode = false;
bool g_is_network_initialized = false;
bool g_ap_status_unavailable_reported = false;
bool g_server_failure_wifi_reset_attempted = false;
bool g_rtc_sync_timeout_deferred_reported = false; // Also marks a deferred or failed sync awaiting retry.
unsigned long g_last_server_failure_wifi_reset_ms = 0;

unsigned long g_last_display_time = 0;

unsigned long g_last_http_get_recieved_millis = 0;
unsigned long g_last_statusUpdate_millis = 0;

bool g_switch_is_open = false;
bool g_alarm_is_active = false;
bool g_timeout_is_active = false;

//--------------------------------------------------
// Alert tone and chirp globals
bool g_alert_tone_is_active = false;
bool g_tone_playing_first_segment = true;
bool g_low_voltage_chirp_active = false;
unsigned long g_tone_stop_time = 0;
unsigned long g_tone_start_time = 0;
unsigned long g_tone_duration = 0;
unsigned int g_tone_frequency_01 = 0;
unsigned int g_tone_frequency_02 = 0;
unsigned long g_tone_segment_duration = 0;
unsigned long g_tone_last_segment_change = 0;

//--------------------------------------------------
// Reported signal strength values
long g_rssi_min = LONG_MAX;
long g_rssi_max = LONG_MIN;
long g_rssi_latest = 0;

//--------------------------------------------------
// Reported client voltages
float g_vIn_min = 3.402823466e+38F;
float g_vIn_max = -3.402823466e+38F;
float g_vIn_latest = 0;
float g_vRaw_latest = 0;
bool g_vIn_has_sample = false;

//--------------------------------------------------
// RTC / NTP related
RTCTime g_last_set_time = {0};
RTCTime g_last_tripped_time = {0};
RTCTime g_last_heartbeat_time = {0};
long g_last_rtc_sync_date = -1; // stored as YYYYMMDD, day of year of last successful NTP sync
bool g_rtc_valid = false;
bool g_rtc_loco_calibration_applied = false;
unsigned long g_last_rtc_sync_attempt_ms = 0;

#ifdef NEVER    
void playAnimationNTimes(uint8_t n)
{
    for (int i = 0; i < n; ++i)
    {
        g_matrix.play(true);
        while (!g_matrix.sequenceDone())
        {
            delay(10);
        }
        delay(500);
    }
}

void playAnimations()
{
    g_matrix.loadSequence(Heartbeat_Batt_9_5);
    playAnimationNTimes(2);
    g_matrix.loadSequence(Heartbeat_Batt_10_0);
    playAnimationNTimes(2);
    g_matrix.loadSequence(Heartbeat_Batt_10_5);
    playAnimationNTimes(2);
    g_matrix.loadSequence(Heartbeat_Batt_11_0);
    playAnimationNTimes(2);
    g_matrix.loadSequence(Heartbeat_Batt_12_0);
    playAnimationNTimes(2);
    g_matrix.loadSequence(Heartbeat_Batt_12_5);
    playAnimationNTimes(2);
    g_matrix.loadSequence(NoHeartbeat_Batt_9_5);
    playAnimationNTimes(2);
    g_matrix.loadSequence(NoHeartbeat_Batt_10_0);
    playAnimationNTimes(2);
    g_matrix.loadSequence(NoHeartbeat_Batt_10_5);
    playAnimationNTimes(2);
    g_matrix.loadSequence(NoHeartbeat_Batt_11_0);
    playAnimationNTimes(2);
    g_matrix.loadSequence(NoHeartbeat_Batt_12_0);
    playAnimationNTimes(2);
    g_matrix.loadSequence(NoHeartbeat_Batt_12_5);
    playAnimationNTimes(2);
}
#endif

//--------------------------------------------------
// SETUP
//--------------------------------------------------
void setup()
{
    Serial.begin(115200);

    //-----------------------------------------------
    // Wait 2 second for the Serial to be established

    unsigned long startSerialTime = millis();
    while (!Serial && millis() - startSerialTime < 2000)
    {
        delay(50);
        digitalWrite(LED_BUILTIN, !digitalRead(LED_BUILTIN));
    }
    digitalWrite(LED_BUILTIN, LOW);

    // Initialize I2C (Wire) and the OLED
    // SSD1306_SWITCHCAPVCC = generate display voltage from 3.3V internally
    if (!display.begin(SSD1306_SWITCHCAPVCC, SCREEN_ADDRESS))
    {
        Serial.println(F("SSD1306 allocation failed"));
        for (;;)
            ; // Don't proceed, loop forever
    }

    // Show initial display buffer contents on the screen --
    // the library initializes this with an Adafruit splash screen.
    display.display();

    // Set pin WIFI_MODE_TEST_PIN as output and Enable INPUT_PULLUP on pin WIFI_MODE_PIN.
    // Drop WIFI_MODE_TEST_PIN low and check WIFI_MODE_TEST_PIN to see if they're jumpered.
    pinMode(WIFI_MODE_TEST_PIN, OUTPUT);
    pinMode(WIFI_MODE_PIN, INPUT_PULLUP);
    digitalWrite(WIFI_MODE_TEST_PIN, LOW);
    delay(5);
    g_use_AP_mode = (digitalRead(WIFI_MODE_PIN) == HIGH);

    g_matrix.begin();
    g_matrix.loadSequence(STARTUP);
    g_matrix.play(true);

    // The Arduino core defaults the LOCO frequency comparison value to 255.
    // This initial value compensates for the measured RTC gain; syncRtcFromNtp()
    // explicitly applies it after NTP succeeds, even if the RTC was already running.
    if (rtc_cfg.clock_source == RTC_CLOCK_SOURCE_LOCO)
    {
        rtc_cfg.freq_compare_value_loco = RTC_LOCO_FREQ_COMPARE_VALUE;
    }

    RTC.begin(); // initialize the built-in RTC


    Serial.println("System Initializing...");

    // Always start with a temporary STA connection to sync RTC via NTP
    Serial.println("Performing initial NTP sync...");
    g_is_network_initialized = handleNetworkTransition(false, !g_use_AP_mode); // temporary STA
    if (g_is_network_initialized)
    {
        if (syncRtcFromNtp())
        {
            g_rtc_sync_timeout_deferred_reported = false;
            Serial.println("RTC refreshed successfully");
        }
        else
        {
            g_rtc_sync_timeout_deferred_reported = true;
            Serial.println("Initial RTC sync failed; it will be retried later.");
        }
    }
    else
    {
        g_rtc_sync_timeout_deferred_reported = true;
        Serial.println("Initial RTC sync skipped: station connection failed.");
    }

    // Now switch to operating in AP mode (if indicated by pin WIFI_MODE_PIN)
    if (g_use_AP_mode)
    {
        g_is_network_initialized = handleNetworkTransition(g_use_AP_mode);
    }
    g_last_rtc_sync_attempt_ms = millis();
    g_last_statusUpdate_millis = millis();

    // Clear the screen (optional – already cleared by begin)
    display.clearDisplay();
}

//--------------------------------------------------
// LOOP
// The main loop function is responsible for continuously processing network health, handling HTTP requests, managing timeouts, and playing audio sequences.
//--------------------------------------------------

void loop()
{
    processNetworkHealth();
    processHttpRequests();
    processTimeout();
    processAlertTone(SPEAKER_PIN);
    processRtcMaintenance(); // periodic RTC refresh, aligned to a recent heartbeat
    processDisplay();
}

/// @brief Update the OLED display with the latest system status, including battery, RSSI, client state, and IP address.
/// @param display The OLED display object to draw on.
/// @note This function handles dimming, clearing the display, and drawing battery, RSSI, client status, and IP address.
void processDisplay()
{
    static int startRow = 0;
    static const char *states[] = {"SET", "TRIPPED", "TIMEOUT"};
    static bool setDim = false;

    if (millis() - g_last_display_time < DISPLAY_UPDATE_INTERVAL_MS)
    {
        return;
    }
    g_last_display_time = millis();

    setDim = !setDim;
    display.dim(setDim);
    if (setDim)
    {
        return; // exit early after setting dim mode
    }

    // Clear the screen
    display.clearDisplay();

    drawBatteryIcon(display, startRow * 16, g_vIn_latest, VOLTAGE_PCT(g_vIn_latest, FULL_VOLTAGE, CUTOFF_VOLTAGE));

    drawRSSI(display, (startRow + 1) % 4 * 16, g_rssi_latest);

    char clientState[16]; // buffer to hold client state text
    RTCTime statusTime;

    switch (g_last_reported_trap_state)
    {
    case TRIPPED:
    case TRIPPED_TIMEOUT:
        statusTime = g_last_tripped_time;
        strncpy(clientState, "TRIPPED", sizeof(clientState) - 1);
        break;
    case SET:
        statusTime = g_last_set_time;
        strncpy(clientState, "SET    ", sizeof(clientState) - 1);
        break;
    case TIMEOUT:
    case SET_TIMEOUT:
        statusTime = g_last_heartbeat_time;
        strncpy(clientState, "TIMEOUT", sizeof(clientState) - 1);
        break;
    case NONE:
    default:
        RTC.getTime(statusTime);
        strncpy(clientState, "N.A.   ", sizeof(clientState) - 1);
        break;
    }
    drawClientStatus(display, (startRow + 2) % 4 * 16, clientState, statusTime);

    drawIPAddress(display, (startRow + 3) % 4 * 16, g_local_ip_addr);
    display.display(); // push buffer to OLED

    startRow = ++startRow % 4;
}

//--------------------------------------------------
// NETWORK HEALTH
// The processNetworkHealth function is responsible for monitoring the network status and handling any necessary transitions between AP and STA modes.
// It periodically checks the network status and triggers appropriate actions if the network is not functioning correctly.
// This function should be called regularly in the main loop to ensure the network health is continuously monitored.
//--------------------------------------------------
void processNetworkHealth()
{
    if (millis() - g_last_network_check_time < NETWORK_CHECK_INTERVAL_MS)
    {
        return;
    }

    g_last_network_check_time = millis();

    bool resetNetwork = false;

    if (!g_is_network_initialized)
    {
        Serial.println("Network not initialized. Retrying...");
        resetNetwork = true;
    }
    else
    {
        uint8_t status = WiFi.status();
        if (g_use_AP_mode)
        {
            if (status == WL_NO_MODULE)
            {
                if (!g_ap_status_unavailable_reported)
                {
                    dumpWifiStatus((wl_status_t)status);
                    Serial.println("AP status unavailable; keeping the successfully started AP.");
                    g_ap_status_unavailable_reported = true;
                }
            }
            else if (status == WL_AP_LISTENING || status == WL_AP_CONNECTED)
            {
                if (g_ap_status_unavailable_reported)
                {
                    Serial.println("AP status reporting recovered.");
                    g_ap_status_unavailable_reported = false;
                }
            }
            else
            {
                g_ap_status_unavailable_reported = false;
                resetNetwork = true;
                dumpWifiStatus((wl_status_t)status);
                Serial.println("AP lost. Restarting...");
            }
        }
        else
        {
            if (status != WL_CONNECTED)
            {
                resetNetwork = true;
                dumpWifiStatus((wl_status_t)status);
                Serial.println("STA disconnected. Reconnecting...");
            }
        }
    }

    if (resetNetwork)
    {
        g_is_network_initialized = handleNetworkTransition(g_use_AP_mode);
        g_last_network_check_time = millis();
    }
}

//--------------------------------------------------
// HTTP SERVER
// The HTTP server handles incoming resource requests and routes them to the appropriate handler functions based on the URI's resource.
// It supports endpoints with the resources status, alert, report, and other custom actions to be defined.
//--------------------------------------------------

//--------------------------------------------------
// 
//--------------------------------------------------
bool getResourceParameter(const char *uri, char *key, char *value, size_t value_size)
{
    if (value == nullptr || value_size == 0)
        return false;

    value[0] = '\0';
    if (uri == nullptr || key == nullptr)
        return false;

    const char *key_value_ptr = strstr(uri, key);

    if (key_value_ptr == NULL)
    {
        return false;
    }

    key_value_ptr += strlen(key);

    size_t i = 0;

    while (*key_value_ptr && *key_value_ptr != '&')
    {
        if (i == value_size - 1)
        {
            value[i] = '\0';
            return false;
        }

        value[i++] = *key_value_ptr++;
    }

    value[i] = '\0';

    return true;
}

///--------------------------------------------------
///@brief The processRequestURI function is responsible for handling the incoming HTTP requests and routing them to the appropriate handler functions based on the URI and state parameter.
/// The getResourceParameter function is used to extract the state parameter from the URI string. It returns true if the state parameter is found and false otherwise.
/// The MAX_STATE_LEN constant defines the maximum length of the state parameter that can be extracted from the URI.
/// The processRequestURI function should be called for each incoming HTTP request to ensure proper routing and handling of the request.
/// The getResourceParameter function should be used within processRequestURI to extract the state parameter from the URI before routing the request to the appropriate handler.
/// The HTTP server should be configured to call processRequestURI for each incoming request to ensure proper handling and routing.
///--------------------------------------------------
void processRequestURI(WiFiClient &client, const char *uri)
{
    static char response_buffer[1024];
    char client_IP_address[16];

//    resetHeartbeatTimer();

    IPAddress remote_ip = client.remoteIP();
    int ip_written = snprintf(client_IP_address, sizeof(client_IP_address), "%u.%u.%u.%u",
                              (unsigned int)remote_ip[0],
                              (unsigned int)remote_ip[1],
                              (unsigned int)remote_ip[2],
                              (unsigned int)remote_ip[3]);
    if (ip_written < 0 || ip_written >= (int)sizeof(client_IP_address))
    {
        handleServerError(client, "Unable to format remote IP address.");
        return;
    }

    if (strncasecmp(uri, "/ping", 5) == 0)
    {
        //--------------------------------------------------
        // PING
        // The ping endpoint just sends back a simple response.
        // The sendHttpResponse function is used to send the HTTP response to the client.
        // The client.stop function is used to close the connection to the client after sending the response.
        // The handleServerError function is used to handle any errors that occur while preparing the HTTP response.
        // The resetHeartbeatTimer function WILL NOT reset the heartbeat timer after handling the report request.
        //--------------------------------------------------
        Serial.println("HTTP PING request received. Sending response: PONG");
        sendHttpResponse(client, 200, REASON_PHRASE_200_OK, "PONG");
    }
    else if (strncasecmp(uri, "/report", 7) == 0)
    {
        //--------------------------------------------------
        // REPORT
        // The report endpoint provides the current state of the system.
        // The response includes the current state as a string.
        // The g_last_reported_trap_state variable holds the current state of the system, which is then converted to a string for the response.
        // The currentStateText variable holds the string representation of the current state, which is then used to construct the HTTP response.
        // The response_buffer variable holds the complete HTTP response, including the current state, which is then sent to the client.
        // The sendHttpResponse function is used to send the HTTP response to the client.
        // The client.stop function is used to close the connection to the client after sending the response.
        // The handleServerError function is used to handle any errors that occur while preparing the HTTP response.
        // The resetHeartbeatTimer function WILL NOT reset the heartbeat timer after handling the report request.
        //--------------------------------------------------
        int written = -1;
        char set_str[32] = "never";
        char tripped_str[32] = "never";
        char hb_str[32] = "never";
        char local_IP_address[16];

        g_local_ip_addr = WiFi.localIP();
        ip_written = snprintf(local_IP_address, sizeof(local_IP_address), "%u.%u.%u.%u",
                              (unsigned int)g_local_ip_addr[0],
                              (unsigned int)g_local_ip_addr[1],
                              (unsigned int)g_local_ip_addr[2],
                              (unsigned int)g_local_ip_addr[3]);
        if (ip_written < 0 || ip_written >= (int)sizeof(local_IP_address))
        {
            handleServerError(client, "Unable to format local IP address.");
            return;
        }

        if (g_rtc_valid)
        {
            if (g_last_set_time.getYear() > 0)
                snprintf(set_str, sizeof(set_str), "%04d-%02d-%02d %02d:%02d",
                         g_last_set_time.getYear(),
                         Month2int(g_last_set_time.getMonth()),
                         g_last_set_time.getDayOfMonth(),
                         g_last_set_time.getHour(),
                         g_last_set_time.getMinutes());
            if (g_last_tripped_time.getYear() > 0)
                snprintf(tripped_str, sizeof(tripped_str), "%04d-%02d-%02d %02d:%02d",
                         g_last_tripped_time.getYear(),
                         Month2int(g_last_tripped_time.getMonth()),
                         g_last_tripped_time.getDayOfMonth(),
                         g_last_tripped_time.getHour(),
                         g_last_tripped_time.getMinutes());
            if (g_last_heartbeat_time.getYear() > 0)
                snprintf(hb_str, sizeof(hb_str), "%04d-%02d-%02d %02d:%02d",
                         g_last_heartbeat_time.getYear(),
                         Month2int(g_last_heartbeat_time.getMonth()),
                         g_last_heartbeat_time.getDayOfMonth(),
                         g_last_heartbeat_time.getHour(),
                         g_last_heartbeat_time.getMinutes());
        }

        if (g_use_AP_mode)
        {
            written = snprintf(response_buffer,
                               sizeof(response_buffer),
                               "Current State: %s\r\nIP Address: %s\r\nSignal strength (RSSI): N.A.\r\nRemote IP Address: %s\r\nRemote (RSSI) current/min/max: %ld/%ld/%ld dBm\r\nLast SET: %s\r\nLast TRIPPED: %s\r\nLast HEARTBEAT: %s\r\nLast vIn: %.2f\r\n",
                               currentTrapStateToString(g_last_reported_trap_state),
                               local_IP_address,
                               client_IP_address,
                               g_rssi_latest, g_rssi_min, g_rssi_max,
                               set_str, tripped_str, hb_str,
                               g_vIn_latest);
        }
        else
        {
            written = snprintf(response_buffer,
                               sizeof(response_buffer),
                               "Current State: %s\r\nIP Address: %s\r\nSignal strength (RSSI): %ld dBm\r\nRemote IP Address: %s\r\nRemote (RSSI) current/min/max: %ld/%ld/%ld dBm\r\nLast SET: %s\r\nLast TRIPPED: %s\r\nLast HEARTBEAT: %s\r\nLast vIn: %.2f\r\n",
                               currentTrapStateToString(g_last_reported_trap_state),
                               local_IP_address,
                               WiFi.RSSI(),
                               client_IP_address,
                               g_rssi_latest, g_rssi_min, g_rssi_max,
                               set_str, tripped_str, hb_str,
                               g_vIn_latest);
        }

        if (written < 0 || written >= sizeof(response_buffer))
        {
            handleServerError(client, "Unexpected buffer overflow preparing HTTP response.");
            return;
        }
        Serial.println("HTTP REPORT request received. Sending response:");
        Serial.println(response_buffer);
        sendHttpResponse(client, 200, REASON_PHRASE_200_OK, response_buffer);
    }
    else
    {
        char state[MAX_STATE_LEN];
        char rssi[MAX_RSSI_LEN];
        char vraw[MAX_VDATA_LEN];
        char vin[MAX_VDATA_LEN];

        if (!getResourceParameter(uri, "state=", state, sizeof(state)))
        {
            Serial.print("Missing or too-long state parameter. URI: ");
            Serial.println(uri);
            sendHttpResponse(client, 400, REASON_PHRASE_400_BadRequest, "Missing or too-long Status/Alert State");
            return;
        }

        if (!getResourceParameter(uri, "rssi=", rssi, sizeof(rssi)) &&
            strstr(uri, "rssi=") != nullptr)
        {
            Serial.println("RSSI parameter too long.");
            rssi[0] = '\0';
        }

        if (!getResourceParameter(uri, "vraw=", vraw, sizeof(vraw)) &&
            strstr(uri, "vraw=") != nullptr)
        {
            Serial.println("VRAW parameter too long.");
            vraw[0] = '\0';
        }

        if (!getResourceParameter(uri, "vin=", vin, sizeof(vin)) &&
            strstr(uri, "vin=") != nullptr)
        {
            Serial.println("VIN parameter too long.");
            vin[0] = '\0';
        }

        if (strlen(rssi) > 0)
        {
            long rssiValue;
            if (parseLong(rssi, &rssiValue))
            {
                updateRssiStats(rssiValue);
            }
            else
            {
                Serial.print("Invalid RSSI value: ");
                Serial.println(rssi);
            }
        }

        if (strlen(vraw) > 0)
        {
            float vRawValue;
            if (parseFloat(vraw, &vRawValue))
            {
                g_vRaw_latest = vRawValue;
            }
            else
            {
                Serial.print("Invalid VRAW value: ");
                Serial.println(vraw);
            }
        }

        if (strlen(vin) > 0)
        {
            float vInValue;
            if (parseFloat(vin, &vInValue))
            {
                updateVInStats(vInValue);
            }
            else
            {
                Serial.print("Invalid VIN value: ");
                Serial.println(vin);
            }
        }

        CurrentState the_incoming_state = (strcasecmp(state, "tripped") == 0) ? TRIPPED : (strcasecmp(state, "set") == 0 ? SET : NONE);
        bool resource_is_status = strncasecmp(uri, "/status", 7) == 0;
        bool resource_is_alert = strncasecmp(uri, "/alert", 6) == 0;

        if (resource_is_status || resource_is_alert)
        {
            switch (the_incoming_state)
            {
            case TRIPPED:
                resetHeartbeatTimer();
                handleStatusTripped();
                sendHttpResponse(client, RESPONSE_CODE_200, REASON_PHRASE_200_OK, resource_is_status ? "Status Tripped OK" : "Alert Tripped OK");
                break;
            case SET:
                resetHeartbeatTimer();
                handleStatusSet();
                sendHttpResponse(client, RESPONSE_CODE_200, REASON_PHRASE_200_OK, resource_is_status ?" Status Set OK" : "Alert Set OK");
                break;
            case NONE:
            default:
                Serial.println(resource_is_status ? "Invalid Status State" : "Invalid Alert State");
                sendHttpResponse(client, RESPONSE_CODE_400, REASON_PHRASE_400_BadRequest, resource_is_status ? "Invalid Status State" : "Invalid Alert State");
                break;
            }
        }
        else
        {
            //--------------------------------------------------
            // UNKNOWN ENDPOINT
            //--------------------------------------------------

            Serial.print("Unknown URI: ");
            Serial.println(uri);

            sendHttpResponse(client, RESPONSE_CODE_404, REASON_PHRASE_404_NotFound, "Unknown URI");
        }
    }
}

//--------------------------------------------------
// HTTP REQUEST HANDLING
// The processHttpRequests function is responsible for handling incoming HTTP requests, parsing the request line, and routing the request
// to the appropriate handler function.
//--------------------------------------------------
void processHttpRequests()
{
    WiFiClient client = g_server.available();

    if (!client)
    {
        return;
    }

    //--------------------------------------------------
    // Read first request line
    //--------------------------------------------------

    client.setTimeout(1000);

    unsigned long timer_start_millis = millis();

    while (!client.available())
    {
        if (millis() - timer_start_millis > 1000)
        {
            Serial.println("Client data timeout");
            client.stop();
            return;
        }

        delay(1);
    }

    char request_line[MAX_REQUEST_LINE];

    size_t len = client.readBytesUntil(
        '\n',
        request_line,
        sizeof(request_line) - 1);
        
    request_line[len] = '\0';

    //--------------------------------------------------
    // Trim trailing CR if present
    //--------------------------------------------------

    if (len > 0 &&
        request_line[len - 1] == '\r')
    {
        request_line[len - 1] = '\0';
        --len;
    }

    //--------------------------------------------------
    // Timeout / empty request
    //--------------------------------------------------

    if (len == 0)
    {
        Serial.println("HTTP request timeout");
        sendHttpResponse(client, RESPONSE_CODE_408, REASON_PHRASE_408_RequestTimeout, "Request Timeout");

        return;
    }

    //--------------------------------------------------
    // Detect possible truncation
    //--------------------------------------------------

    if (len >= sizeof(request_line) - 1)
    {
        Serial.println("HTTP request line too long");
        sendHttpResponse(client, RESPONSE_CODE_414, REASON_PHRASE_414_URITooLong, "URI Too Long");
    
        return;
    }

    //--------------------------------------------------
    // Parse request line
    //--------------------------------------------------

    char method[MAX_METHOD_LEN];
    char uri[MAX_URI_LEN];

    int fields = sscanf(request_line, "%7s %127s", method, uri);

    if (fields != 2)
    {
        static char response_buffer[1024];

        int written = snprintf(response_buffer, sizeof(response_buffer), "Malformed request: <%s>", request_line);

        if (written < 0 || written >= sizeof(response_buffer))
        {
            Serial.println("Malformed HTTP request");
        }
        else
        {
            Serial.println(response_buffer);
        }
        sendHttpResponse(client, RESPONSE_CODE_400, REASON_PHRASE_400_BadRequest, "Malformed request");

        return;
    }

    //--------------------------------------------------
    // Verify HTTP method
    //--------------------------------------------------

    if (strcasecmp(method, "GET") != 0)
    {
        Serial.print("Unsupported method: ");
        Serial.println(method);

        sendHttpResponse(client, RESPONSE_CODE_405, REASON_PHRASE_405_MethodNotAllowed, "HTTP method not supported");
 
        return;
    }

    //--------------------------------------------------
    // Ignore browser favicon requests
    //--------------------------------------------------

    if (strncasecmp(uri, "/favicon.ico", 12) == 0)
    {
        sendHttpResponse(client, RESPONSE_CODE_404, REASON_PHRASE_404_NotFound, "Not Found");
        return;
    }

    //--------------------------------------------------
    // Application request processing
    //--------------------------------------------------

    processRequestURI(client, uri);
    g_last_http_get_recieved_millis = millis();
    
    if (client.connected())
    {
        client.flush();
        delay(10);
        client.stop();
    }
}

//--------------------------------------------------
// SERVER ERROR HANDLING
// The handleServerError function is responsible for sending a 500 Internal Server Error response to the client.
//--------------------------------------------------
void handleServerError(WiFiClient &client, const char *message)
{
    sendHttpResponse(client, RESPONSE_CODE_500, REASON_PHRASE_500_InternalServerError, message);
}

//--------------------------------------------------
// HTTP RESPONSE SENDING
// The sendHttpResponse function is responsible for sending an HTTP response to the client with the specified status code, reason phrase, and message.
//--------------------------------------------------
void sendHttpResponse(WiFiClient &client, int status_code, const char *reason_phrase, const char *message)
{
    RTCTime now;
    static char response_buffer[1024];

    int written = snprintf(response_buffer, sizeof(response_buffer), "HTTP/1.1 %d %s", status_code, reason_phrase);

    if (written < 0 || written >= sizeof(response_buffer))
    {
        handleServerError(client, "Unexpected buffer overflow preparing HTTP response.");
        return;
    }

    RTC.getTime(now);
    size_t body_length = (message != nullptr) ? strlen(message) : 0;

    client.println(response_buffer);
    client.println("Content-Type: text/plain");

    client.print("X-Server-Time: ");
    client.println(now.getUnixTime());

    client.print("Content-Length: ");
    client.println(body_length);

    client.println("Connection: close");
    client.println();

    if (message != nullptr)
    {
        client.print(message);
    }
    client.flush();
    delay(10);
    client.stop();
}

static void resetWifiModuleAfterServerStartFailure()
{
    unsigned long now = millis();
    if (g_server_failure_wifi_reset_attempted &&
        now - g_last_server_failure_wifi_reset_ms < SERVER_FAILURE_WIFI_RESET_INTERVAL_MS)
    {
        return;
    }

    g_server_failure_wifi_reset_attempted = true;
    g_last_server_failure_wifi_reset_ms = now;
    Serial.println("Resetting WiFi module to clear a stale HTTP server socket.");
    WiFi.end();
}

//--------------------------------------------------
// NETWORK TRANSITION
// The handleNetworkTransition function is responsible for switching the network mode between Access Point (AP) and Station (STA) modes.
// The function takes a boolean parameter 'make_AP' to determine whether to switch to Access Point mode or Station mode.
// The boolean parameter 'start_http_server' ...
// The function handles both the AP and STA modes, including establishing the connection, setting up the server, and updating the network state.
// The function ensures that the network transition is handled gracefully, with appropriate error handling and status reporting.
//--------------------------------------------------
bool handleNetworkTransition(bool make_AP, bool start_http_server)
{
    bool is_initialized = false;

    Serial.println("\n--- Setting Network Mode ---");
    g_ap_status_unavailable_reported = false;

    // Clean up previous state
    g_server.end(); // stop accepting new clients

    if (make_AP)
    {
        Serial.println("Mode: Access Point (AP)");
        Serial.print("Firmware version: ");
        Serial.println(WiFi.firmwareVersion());

        // Use the AP IP overload; the three-address overload is for IP, DNS, and gateway.
        WiFi.config(AP_IP);

        uint8_t rc = WiFi.beginAP(ap_ssid, ap_pass);
        Serial.print("beginAP returned: ");
        Serial.println(rc);

        wl_status_t status = (wl_status_t)rc;
        Serial.print("beginAP status: ");
        Serial.print((int)status);
        Serial.print(" (");
        Serial.print(wifiStatusToString(status));
        Serial.println(")");

        if (status == WL_NO_MODULE)
            Serial.println("No WiFi module found!");

        if (status == WL_AP_LISTENING || status == WL_AP_CONNECTED)
        {
            g_local_ip_addr = WiFi.localIP();
            Serial.print("IP: ");
            Serial.println(g_local_ip_addr);
            g_server.begin();
            if (g_server)
            {
                g_server_failure_wifi_reset_attempted = false;
                Serial.print("AP established. IP address: ");
                Serial.println(g_local_ip_addr);
                is_initialized = true;
            }
            else
            {
                Serial.println("Error: Failed to start HTTP server on the AP.");
                resetWifiModuleAfterServerStartFailure();
                g_server.end();
            }
        }
        else
        {
            Serial.println("Error: Failed to establish Access Point.");
            g_server.end();
        }
    }
    else
    {
        Serial.print("Mode: Station (STA) - Connecting to ");
        Serial.println(sta_ssid);

        // Configure static IP before begin()
        WiFi.config(STA_STATIC_IP, STA_DNS, STA_GATEWAY, STA_SUBNET);

        if (WiFi.begin(sta_ssid, sta_pass))
        {
            int attempts = 0;
            while (WiFi.status() != WL_CONNECTED && attempts < WIFI_CONNECT_ATTEMPTS)
            {
                delay(WIFI_CONNECT_DELAY_MS);
                Serial.print(".");
                attempts++;
            }
            Serial.println();

            if (WiFi.status() == WL_CONNECTED)
            {
                // With a static IP we should already have a valid address
                g_local_ip_addr = WiFi.localIP();
                bool haveValidIP = (g_local_ip_addr != IPAddress(0, 0, 0, 0));

                if (haveValidIP)
                {
                    Serial.println("Connected successfully!");
                    Serial.print("IP Address: ");
                    Serial.println(g_local_ip_addr);
                    Serial.print("signal strength (RSSI): ");
                    Serial.print(WiFi.RSSI());
                    Serial.println(" dBm");

                    if (start_http_server)
                    {
                        g_server.begin();
                        if (g_server)
                        {
                            g_server_failure_wifi_reset_attempted = false;
                            is_initialized = true;
                        }
                        else
                        {
                            Serial.println("Error: Failed to start HTTP server on the station.");
                            resetWifiModuleAfterServerStartFailure();
                            g_server.end();
                        }
                    }
                    else
                    {
                        is_initialized = true;
                    }
                }
                else
                {
                    Serial.println("Error: Failed to obtain a valid IP address.");
                    g_server.end();
                }
            }
            else
            {
                Serial.println("Error: Failed to connect to WiFi.");
                dumpWifiStatus((wl_status_t)WiFi.status());
                g_server.end();
            }
        }
        else
        {
            Serial.println("Error: WiFi hardware not responding.");
            g_server.end();
        }
    }
    return is_initialized;
}


//--------------------------------------------------
// TIMER MANAGEMENT
//--------------------------------------------------
// HEARTBEAT MANAGEMENT
// The resetHeartbeatTimer function resets the heartbeat timer, indicating that the system is active.
//--------------------------------------------------
void resetHeartbeatTimer()
{
    g_last_statusUpdate_millis = millis();
    if (g_rtc_valid)
    {
        RTC.getTime(g_last_heartbeat_time);
    }

    if (g_timeout_is_active)
    {
        g_timeout_is_active = false;

        Serial.println("Heartbeat restored");
    }
}

//--------------------------------------------------
// The processTimeout function is responsible for handling the heartbeat timeout.
// It checks if the time since the last update has exceeded the heartbeat timeout and triggers the appropriate actions if necessary.
//--------------------------------------------------
void processTimeout()
{
    // Check if the heartbeat timeout has been reached, even if we are already in a timeout state.
    if (millis() - g_last_statusUpdate_millis >= HEARTBEAT_TIMEOUT_MS)
    {
        g_timeout_is_active = true;
        g_last_statusUpdate_millis = millis();
        handleTimeout();
    }
}

//--------------------------------------------------
// AUDIO
//--------------------------------------------------
// AUDIO MANAGEMENT
// The startToneFor function initiates a tone sequence on the specified pin with the given frequencies and durations.
// The processAlertTone function handles the progression of the tone sequence, switching between segments and stopping the tone when the total duration is reached.
//--------------------------------------------------
void startToneFor(uint8_t tone_pin, unsigned int frequency1, unsigned int frequency2, unsigned long segment_duration_millis, unsigned long duration_millis)
{
    g_tone_frequency_01 = frequency1;
    g_tone_frequency_02 = frequency2;

    g_tone_segment_duration = segment_duration_millis;

    g_tone_duration = duration_millis;
    g_tone_start_time = millis();
    g_tone_last_segment_change = g_tone_start_time;

    g_tone_playing_first_segment = true;
    g_alert_tone_is_active = true;

    if (frequency1 > 0)
    {
        tone(tone_pin, frequency1);
    }
    else
    {
        noTone(tone_pin);
    }
}

//--------------------------------------------------
// AUDIO PROCESSING
// The processAlertTone function is responsible for managing the audio output, including switching between tone segments and stopping the tone when the total duration is reached.
// It should be called regularly in the main loop to ensure the audio sequence progresses correctly.
//--------------------------------------------------
void processAlertTone(uint8_t tone_pin)
{
    const bool voltage_below_threshold =
        g_vIn_has_sample && g_vIn_latest < CUTOFF_VOLTAGE;
    const bool voltage_recovered =
        g_vIn_has_sample && g_vIn_latest > CUTOFF_VOLTAGE;

    if (voltage_below_threshold || (g_low_voltage_chirp_active && !voltage_recovered))
    {
        if (!g_low_voltage_chirp_active ||
            !g_alert_tone_is_active ||
            g_tone_frequency_01 != TONE_A5 ||
            g_tone_frequency_02 != 0 ||
            g_tone_segment_duration != CHIRP_MS ||
            g_tone_duration != 0)
        {
            startToneFor(tone_pin, TONE_A5, 0, CHIRP_MS, 0);
        }
        g_low_voltage_chirp_active = true;
    }
    else if (g_low_voltage_chirp_active && voltage_recovered)
    {
        g_low_voltage_chirp_active = false;
        forceQuitTone(tone_pin);

        if (g_last_reported_trap_state == TRIPPED ||
            (g_last_reported_trap_state == TRIPPED_TIMEOUT && g_alarm_is_active))
        {
            startToneFor(tone_pin, TONE_A4, TONE_A5, 300, 0);
        }
    }

    if (!g_alert_tone_is_active)
    {
        // If additional audio types are added in the future, handle them here.
        // For now, just return.
        return;
    }

    unsigned long now = millis();

    //--------------------------------------------------
    // Check total runtime
    //--------------------------------------------------
    if ((g_tone_duration > 0) &&
        (now - g_tone_start_time >= g_tone_duration))
    {
        forceQuitTone(tone_pin);
        return;
    }

    //--------------------------------------------------
    // Time to switch segments?
    //--------------------------------------------------
    if (g_tone_segment_duration > 0 && now - g_tone_last_segment_change >= g_tone_segment_duration)
    {
        g_tone_last_segment_change = now;

        g_tone_playing_first_segment = !g_tone_playing_first_segment;

        // If both toneFrequency1 and g_tone_frequency_02 are zero, noTone will be called in both segments.
        if (g_tone_playing_first_segment)
        {
            if (g_tone_frequency_01 > 0)
            {
                tone(tone_pin, g_tone_frequency_01);
            }
            else
            {
                noTone(tone_pin);
            }
        }
        else
        {
            if (g_tone_frequency_02 > 0)
            {
                tone(tone_pin, g_tone_frequency_02);
            }
            else
            {
                noTone(tone_pin);
            }
        }
    }
}

//--------------------------------------------------
// FORCE QUIT TONE
// The forceQuitTone function is responsible for immediately stopping the tone and resetting the audio state.
// It ensures that the speaker is turned off and all relevant variables are cleared.
//--------------------------------------------------
void forceQuitTone(uint8_t tone_pin)
{
    g_alert_tone_is_active = false;

    g_tone_start_time = 0;
    g_tone_duration = 0;

    g_tone_frequency_01 = 0;
    g_tone_frequency_02 = 0;

    g_tone_segment_duration = 0;
    g_tone_last_segment_change = 0;

    g_tone_playing_first_segment = true;

    noTone(tone_pin);

    Serial.println("Speaker OFF");
}

void printStatusAlert(char *statusAlert, long rssi, float vIn, float vRaw)
{
    char response_buffer[128];

    int written = snprintf(response_buffer,
                           sizeof(response_buffer),
                           "%s, Signal strength (RSSI): %ld dBm, vIn raw: %.2f, vIn: %.2f",
                           statusAlert,
                           rssi,
                           vRaw,
                           vIn);

    if (written < 0 || written >= sizeof(response_buffer))
    {
        Serial.println(statusAlert);
    }
    else
    {
        Serial.println(response_buffer);
    }
}


//--------------------------------------------------
// ALERT PROCESSING
//--------------------------------------------------
// ALERT TRIPPED
// The handleAlertTripped function is responsible for managing the alert tripped event by printing an "ALERT TRIPPED" message to the serial output.
// It updates the switch and alarm states, starts a tone on the specified speaker pin, and calls the displayAlertTripped function to update the display.
//--------------------------------------------------
void handleAlertTripped()
{
    printStatusAlert("ALERT TRIPPED", g_rssi_latest, g_vIn_latest, g_vRaw_latest);

    if (g_rtc_valid && g_last_reported_trap_state != TRIPPED)
    {
        RTC.getTime(g_last_tripped_time);
    }
    g_last_reported_trap_state = TRIPPED;
    g_switch_is_open = true;
    g_alarm_is_active = true;

    startToneFor(SPEAKER_PIN,TONE_A4, TONE_A5, 300, 0);

    displayAlertTripped();
}

//--------------------------------------------------
// ALERT SET
// The handleAlertSet function is responsible for managing the alert set event by printing an "ALERT SET" message to the serial output.
// It updates the switch and alarm states, stops any active alert tone, and calls the displaySet function to update the display.
//--------------------------------------------------
void handleAlertSet()
{
    printStatusAlert("ALERT SET", g_rssi_latest, g_vIn_latest, g_vRaw_latest);

    if (g_rtc_valid && g_last_reported_trap_state != SET)
    {
        RTC.getTime(g_last_set_time);
    }
    g_last_reported_trap_state = SET;
    g_switch_is_open = false;
    g_alarm_is_active = false;

    if (g_alert_tone_is_active)
    {
        forceQuitTone(SPEAKER_PIN);
    }
    displaySet();
}

//--------------------------------------------------
// STATUS PROCESSING
//--------------------------------------------------

//--------------------------------------------------
// STATUS TRIPPED
// The handleStatusTripped function is responsible for managing the status tripped event by printing a "STATUS TRIPPED" message to the serial output.
// It updates the switch state, starts a tone on the specified speaker pin, and calls the displayTripped function to update the display.
//--------------------------------------------------
void handleStatusTripped()
{
    printStatusAlert("STATUS TRIPPED", g_rssi_latest, g_vIn_latest, g_vRaw_latest);

    if (g_rtc_valid && g_last_reported_trap_state != TRIPPED)
    {
        RTC.getTime(g_last_tripped_time);
    }
    g_last_reported_trap_state = TRIPPED;
    g_switch_is_open = true;

    startToneFor(SPEAKER_PIN, TONE_A4, TONE_A5, 300, 0);

    displayTripped();
}


//--------------------------------------------------
// STATUS SET
// The handleStatusSet function is responsible for managing the status set event by printing a "STATUS SET" message to the serial output.
// It updates the switch and alarm states, stops any active alert tone, and calls the displaySet function to update the display.
//--------------------------------------------------
void handleStatusSet()
{
    printStatusAlert("STATUS SET", g_rssi_latest, g_vIn_latest, g_vRaw_latest);

    if (g_rtc_valid && g_last_reported_trap_state != SET)
    {
        RTC.getTime(g_last_set_time);
    }
    g_last_reported_trap_state = SET;
    g_switch_is_open = false;
    g_alarm_is_active = false;

    if (g_alert_tone_is_active)
    {
        forceQuitTone(SPEAKER_PIN);
    }
    displaySet();
}

//--------------------------------------------------
// TIMEOUT
// The handleTimeout function is responsible for managing timeout events by printing a "HEARTBEAT TIMEOUT" message to the serial output.
// If an alarm is not active, it initiates a tone on a specified speaker pin and subsequently calls the displayTimeout function to update the display.
//--------------------------------------------------
void handleTimeout()
{
    printStatusAlert("HEARTBEAT TIMEOUT", g_rssi_latest, g_vIn_latest, g_vRaw_latest);

    switch (g_last_reported_trap_state)
    {
        case TRIPPED:
        case TRIPPED_TIMEOUT:
            g_last_reported_trap_state = TRIPPED_TIMEOUT;
            break;
        case SET:
        case SET_TIMEOUT:
            g_last_reported_trap_state = SET_TIMEOUT;
            break;
        default:
            g_last_reported_trap_state = TIMEOUT;
            break;
    }

    if (!g_alarm_is_active)
    {
        startToneFor(SPEAKER_PIN, TONE_A3, 0, 300, TIMEOUT_TONE_DURATION_MS);
    }

    displayTimeout();
}

//--------------------------------------------------
// Function to display text on the LED matrix
// The displayMatrixText function is responsible for rendering text on the LED matrix display.
// Parameters:
//   matrix - The LED matrix object on which to display the text.
//   text   - The text to be displayed.
// Returns:
//   None.
//--------------------------------------------------
void displayMatrixText(ArduinoLEDMatrix &matrix, const char *text)
{
    // Begin drawing on the LED matrix
    matrix.beginDraw();

    // Set the stroke color to white (0xFFFFFFFF)
    matrix.stroke(0xFFFFFFFF);

    // Set the font for the text
    matrix.textFont(Font_4x6);

    // Begin text rendering at position (0, 1) with a foreground color of white (0xFFFFFF)
    matrix.beginText(0, 1, 0xFFFFFF);

    // Print the provided text
    matrix.println(text);

    // End text rendering
    matrix.endText();

    // Finish drawing and update the display
    matrix.endDraw();
}

//--------------------------------------------------
// DISPLAY TRIPPED
// The displayTripped function is responsible for updating the LED matrix display to indicate that the status is tripped.
// It loads the appropriate sequence based on whether the device is in AP mode or not and plays the sequence.
//--------------------------------------------------
void displayTripped()
{
    // Serial.println("Display Tripped Status");
    if (g_use_AP_mode)
    {
        g_matrix.loadSequence(LIVE_CAUGHT);
    }
    else
    {
        g_matrix.loadSequence(DEBUG_CAUGHT);
    }
    g_matrix.play(true);
}

//--------------------------------------------------
// DISPLAY SET
// The displaySet function is responsible for updating the LED matrix display to indicate that the status is set.
// It loads the appropriate sequence based on whether the device is in AP mode or not and plays the sequence.
//--------------------------------------------------
void displaySet()
{
    if (g_vIn_latest <= CUTOFF_VOLTAGE)
    {
        g_matrix.loadSequence(Heartbeat_Batt_Low);
    }
    else if (g_vIn_latest < 10.0)
        {
            g_matrix.loadSequence(Heartbeat_Batt_9_5);
        }
        else if (g_vIn_latest < 10.5)
        {
            g_matrix.loadSequence(Heartbeat_Batt_10_0);
        }
        else if (g_vIn_latest < 11.0)
        {
            g_matrix.loadSequence(Heartbeat_Batt_10_5);
        }
        else if (g_vIn_latest < 11.5)
        {
            g_matrix.loadSequence(Heartbeat_Batt_11_0);
        }
        else if (g_vIn_latest < 12.0)
        {
            g_matrix.loadSequence(Heartbeat_Batt_11_5);
        }
        else if (g_vIn_latest < 12.5)
        {
            g_matrix.loadSequence(Heartbeat_Batt_12_0);
        }
        else
        {
            g_matrix.loadSequence(Heartbeat_Batt_12_5);
        }
    g_matrix.play(true);
}

//--------------------------------------------------
// DISPLAY ALERT TRIPPED
// The displayAlertTripped function is responsible for updating the LED matrix display to indicate that an alert has been tripped.
// It loads the appropriate sequence based on whether the device is in AP mode or not and plays the sequence.
//--------------------------------------------------
void displayAlertTripped()
{
    // Serial.println("Display Tripped Alert");
    if (g_use_AP_mode)
    {
        g_matrix.loadSequence(LIVE_CAUGHT);
    }
    else
    {
        g_matrix.loadSequence(DEBUG_CAUGHT);
    }
    g_matrix.play(true);
}

//--------------------------------------------------
// DISPLAY TIMEOUT
// The displayTimeout function is responsible for updating the LED matrix display to indicate that a timeout has occurred.
// It loads the appropriate sequence based on whether the device is in AP mode or not and plays the sequence.
//--------------------------------------------------
void displayTimeout()
{
    if (g_vIn_latest <= CUTOFF_VOLTAGE)
    {
        g_matrix.loadSequence(NoHeartbeat_Batt_Low);
    }
    else if (g_vIn_latest < 10.0)
    {
        g_matrix.loadSequence(NoHeartbeat_Batt_9_5);
    }
    else if (g_vIn_latest < 10.5)
    {
        g_matrix.loadSequence(NoHeartbeat_Batt_10_0);
    }
    else if (g_vIn_latest < 11.0)
    {
        g_matrix.loadSequence(NoHeartbeat_Batt_10_5);
    }
    else if (g_vIn_latest < 11.5)
    {
        g_matrix.loadSequence(NoHeartbeat_Batt_11_0);
    }
    else if (g_vIn_latest < 12.0)
    {
        g_matrix.loadSequence(NoHeartbeat_Batt_11_5);
    }
    else if (g_vIn_latest < 12.5)
    {
        g_matrix.loadSequence(NoHeartbeat_Batt_12_0);
    }
    else
    {
        g_matrix.loadSequence(NoHeartbeat_Batt_12_5);
    }
    g_matrix.play(true);
}

//--------------------------------------------------
// WIFI STATUS TO STRING
// The wifiStatusToString function converts a WiFi status code to a human-readable string.
//--------------------------------------------------
const char *wifiStatusToString(wl_status_t status)
{
    switch (status)
    {
    case WL_NO_SHIELD:
        return "WL_NO_SHIELD";
    case WL_IDLE_STATUS:
        return "WL_IDLE_STATUS";
    case WL_NO_SSID_AVAIL:
        return "WL_NO_SSID_AVAIL";
    case WL_SCAN_COMPLETED:
        return "WL_SCAN_COMPLETED";
    case WL_CONNECTED:
        return "WL_CONNECTED";
    case WL_CONNECT_FAILED:
        return "WL_CONNECT_FAILED";
    case WL_CONNECTION_LOST:
        return "WL_CONNECTION_LOST";
    case WL_DISCONNECTED:
        return "WL_DISCONNECTED";
    case WL_AP_LISTENING:
        return "WL_AP_LISTENING";
    case WL_AP_CONNECTED:
        return "WL_AP_CONNECTED";
    case WL_AP_FAILED:
        return "WL_AP_FAILED";
    default:
        return "UNKNOWN";
    }
}

//--------------------------------------------------
// CURRENT STATE TO STRING
// The currentTrapStateToString function converts a current state code to a human-readable string.
//--------------------------------------------------
const char *currentTrapStateToString(CurrentState state)
{
    switch (state)
    {
    case NONE:
        return "NONE";
    case TRIPPED:
        return "TRIPPED";
    case SET:
        return "SET";
    case TIMEOUT:
        return "TIMEOUT";
    case TRIPPED_TIMEOUT:
        return "TRIPPED_TIMEOUT";
    case SET_TIMEOUT:
        return "SET_TIMEOUT";
    default:
        return "UNKNOWN";
    }
}

//--------------------------------------------------
// DUMP WIFI STATUS
// The dumpWifiStatus function prints the current WiFi status to the serial monitor.
//--------------------------------------------------
void dumpWifiStatus(wl_status_t status)
{
    Serial.print("WiFi.status() = ");
    Serial.print((int)status);
    Serial.print(" (");
    Serial.print(wifiStatusToString(status));
    Serial.println(")");
}

//--------------------------------------------------
// UPDATE RSSI STATS
// The updateRssiStats function updates the RSSI (Received Signal Strength Indicator) statistics based on the provided RSSI value.
// It updates the latest RSSI value, as well as the minimum and maximum RSSI values observed so far.
//--------------------------------------------------
void updateRssiStats(long rssi)
{
    g_rssi_latest = rssi;

    if (rssi < g_rssi_min)
    {
        g_rssi_min = rssi;
    }
    else
    {
        if (rssi > g_rssi_max)
        {
            g_rssi_max = rssi;
        }
    }
}

//--------------------------------------------------
// UPDATE VIn STATS
// The updateVInStats function updates the VIn (raw voltage) statistics based on the provided VIn value.
// It updates the latest VIn value, as well as the minimum and maximum VIn values observed so far.
//--------------------------------------------------
void updateVInStats(float vIn)
{
    g_vIn_latest = vIn;
    g_vIn_has_sample = true;

    if (vIn < g_vIn_min)
    {
        g_vIn_min = vIn;
    }
    else
    {
        if (vIn > g_vIn_max)
        {
            g_vIn_max = vIn;
        }
    }
}

// Simple NTP client using existing g_udp. Returns true on success.
// Sets RTC to local time.
bool syncRtcFromNtp()
{
    const int NTP_PACKET_SIZE = 48;
    const char *ntpServer = "pool.ntp.org";
    const int ntpPort = 123;
    byte packetBuffer[NTP_PACKET_SIZE];

    memset(packetBuffer, 0, NTP_PACKET_SIZE);
    packetBuffer[0] = 0b11100011; // LI, Version, Mode
    packetBuffer[1] = 0;
    packetBuffer[2] = 6;
    packetBuffer[3] = 0xEC;

    g_udp.begin(2390);

    if (!g_udp.beginPacket(ntpServer, ntpPort))
    {
        Serial.println("NTP: beginPacket failed");
        g_udp.stop();
        return false;
    }

    g_udp.write(packetBuffer, NTP_PACKET_SIZE);

    if (!g_udp.endPacket())
    {
        Serial.println("NTP: endPacket failed");
        g_udp.stop();
        return false;
    }

    unsigned long start = millis();

    while (millis() - start < 2000)
    {
        int packet_size = g_udp.parsePacket();
        if (packet_size > 0)
        {
            if (packet_size < NTP_PACKET_SIZE)
            {
                Serial.println("NTP: response packet too short");
                while (g_udp.available() > 0)
                    g_udp.read();
                continue;
            }

            int bytes_read = g_udp.read(packetBuffer, sizeof(packetBuffer));
            if (bytes_read != NTP_PACKET_SIZE)
            {
                Serial.println("NTP: incomplete response packet");
                continue;
            }

            unsigned long highWord = word(packetBuffer[40], packetBuffer[41]);
            unsigned long lowWord = word(packetBuffer[42], packetBuffer[43]);
            unsigned long secsSince1900 = (highWord << 16) | lowWord;
            const unsigned long seventyYears = 2208988800UL;
            unsigned long epoch = secsSince1900 - seventyYears;
            long offset = getChicagoOffsetSeconds(epoch);
            time_t localEpoch = (time_t)epoch + offset;

            //
            // Capture RTC BEFORE updating it
            //
            RTCTime rtcBefore;
            RTC.getTime(rtcBefore);

            long rtcEpochBefore = (long)rtcBefore.getUnixTime();
            long driftSeconds = (long)localEpoch - rtcEpochBefore;

            //
            // Create corrected time
            //
            RTCTime t(localEpoch);

            if (!g_rtc_loco_calibration_applied &&
                rtc_cfg.clock_source == RTC_CLOCK_SOURCE_LOCO)
            {
                rtc_cfg.freq_compare_value_loco = RTC_LOCO_FREQ_COMPARE_VALUE;
                const fsp_err_t calibration_result = R_RTC_ClockSourceSet(&rtc_ctrl);
                if (calibration_result == FSP_SUCCESS)
                {
                    g_rtc_loco_calibration_applied = true;
                    Serial.print("RTC LOCO frequency compare applied: ");
                    Serial.println(RTC_LOCO_FREQ_COMPARE_VALUE);
                }
                else
                {
                    Serial.print("RTC LOCO calibration failed; FSP error: ");
                    Serial.println((int)calibration_result);
                }
            }

            //
            // Update RTC immediately
            //
            RTC.setTime(t);

            //
            // Verify what RTC now contains
            //
            RTCTime rtcAfter;
            RTC.getTime(rtcAfter);

            g_rtc_valid = true;
            g_last_rtc_sync_date = makeDateStamp(t);

            Serial.println();
            Serial.println("========== RTC SYNC ==========");

            Serial.print("UTC epoch       : ");
            Serial.println(epoch);

            Serial.print("Local epoch     : ");
            Serial.println((long)localEpoch);

            Serial.print("RTC before epoch: ");
            Serial.println(rtcEpochBefore);

            Serial.print("Drift (seconds) : ");
            Serial.println(driftSeconds);

            Serial.print("Drift (minutes) : ");
            Serial.println((double)driftSeconds / 60.0, 3);

            Serial.print("RTC after epoch : ");
            Serial.println((long)rtcAfter.getUnixTime());

            Serial.println("==============================");
            Serial.println();

            g_udp.stop();
            return true;
        }

        delay(10);
    }

    Serial.println("NTP: timeout waiting for reply");
    g_udp.stop();
    return false;
}

//--------------------------------------------------
// RTC SYNC EVENT QUIET PERIOD CHECK
// Defer synchronization until 60 seconds have passed since the most recent status, alert, or timeout.
//--------------------------------------------------
static bool rtcSyncHasEventQuietPeriod()
{
    if (millis() - g_last_http_get_recieved_millis < RTC_SYNC_EVENT_QUIET_PERIOD_MS)
    {
        if (!g_rtc_sync_timeout_deferred_reported)
        {
            Serial.println("RTC refresh deferred: waiting 60 seconds after the latest status, alert, or timeout.");
            g_rtc_sync_timeout_deferred_reported = true;
        }
        return false;
    }

    return true;
}

//--------------------------------------------------
// Called from loop(). Performs a periodic refresh after the latest status, alert, or timeout event.
// The processRtcMaintenance function checks if it's time to perform an RTC synchronization based on the defined intervals and conditions.
// It handles network transitions, attempts to synchronize the RTC from NTP, and manages the state of the synchronization process, including reporting success or failure.
//--------------------------------------------------
void processRtcMaintenance()
{
    const unsigned long since_last_attempt_ms = millis() - g_last_rtc_sync_attempt_ms;  // the time since the last sync (or sync attempt)
    const bool regular_sync_due = since_last_attempt_ms >= SYNC_INTERVAL_MS;            // The next sync is due based on the elapsed time of last sync (or attempt)
    const bool retry_due = g_rtc_sync_timeout_deferred_reported &&
                           since_last_attempt_ms >= RTC_SYNC_RETRY_INTERVAL_MS;
    if (!regular_sync_due && !retry_due)
        return;

    if (!rtcSyncHasEventQuietPeriod())
        return;

    Serial.println("Periodic RTC refresh (60 seconds after the latest status, alert, or timeout)");

    bool was_AP = g_use_AP_mode;

    if (was_AP)
    {
        g_is_network_initialized =
            handleNetworkTransition(false, false); // temporary STA without an HTTP listener
    }

    if (!g_is_network_initialized)
    {
        g_rtc_sync_timeout_deferred_reported = true;
        Serial.println("RTC refresh skipped: failed to connect to STA; retry queued.");
    }
    else if (rtcSyncHasEventQuietPeriod())
    {
        g_rtc_sync_timeout_deferred_reported = false;
        if (syncRtcFromNtp())
        {
            Serial.println("RTC refreshed successfully");
        }
        else
        {
            g_rtc_sync_timeout_deferred_reported = true;
            Serial.println("RTC refresh failed; retry queued for the next eligible window.");
        }
    }

    if (was_AP)
    {
        g_is_network_initialized =
            handleNetworkTransition(true); // return to AP
    }

    // Keep failed attempts from retriggering on every loop iteration.
    g_last_rtc_sync_attempt_ms = millis();
}

