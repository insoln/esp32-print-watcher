#include <LovyanGFX.hpp>
#include "esp_camera.h"
#include <WiFi.h>
#include <WebServer.h>
#include "secrets.h"

// ── Camera pins ───────────────────────────────────────────────────────────
#define CAM_PWDN   -1
#define CAM_RESET  -1
#define CAM_XCLK   15
#define CAM_SIOD    4
#define CAM_SIOC    5
#define CAM_Y9     16
#define CAM_Y8     17
#define CAM_Y7     18
#define CAM_Y6     12
#define CAM_Y5     10
#define CAM_Y4      8
#define CAM_Y3      9
#define CAM_Y2     11
#define CAM_VSYNC   6
#define CAM_HREF    7
#define CAM_PCLK   13

// ── Display pins (all right-side, RST on 14) ─────────────────────────────
#define LCD_CLK   45
#define LCD_MOSI   1
#define LCD_MISO  -1
#define LCD_CS    21
#define LCD_DC    47
#define LCD_RST   14
#define LCD_BL    38

class LGFX : public lgfx::LGFX_Device {
    lgfx::Panel_ILI9488 _panel;
    lgfx::Bus_SPI       _bus;
public:
    LGFX() {
        { auto cfg = _bus.config();
          cfg.spi_host    = SPI2_HOST; cfg.spi_mode = 0;
          cfg.freq_write  = 40000000;  cfg.freq_read = 16000000;
          cfg.spi_3wire   = false;     cfg.use_lock  = true;
          cfg.dma_channel = SPI_DMA_CH_AUTO;
          cfg.pin_sclk = LCD_CLK; cfg.pin_mosi = LCD_MOSI;
          cfg.pin_miso = LCD_MISO; cfg.pin_dc   = LCD_DC;
          _bus.config(cfg); _panel.setBus(&_bus); }
        { auto cfg = _panel.config();
          cfg.pin_cs = LCD_CS; cfg.pin_rst = LCD_RST; cfg.pin_busy = -1;
          cfg.panel_width = 320; cfg.panel_height = 480;
          cfg.readable = false; cfg.invert = false;
          cfg.rgb_order = false; cfg.dlen_16bit = false;
          cfg.bus_shared = true;
          _panel.config(cfg); }
        setPanel(&_panel);
    }
};

static LGFX tft;
static WebServer server(80);

static bool initCamera() {
    camera_config_t cfg = {};
    cfg.pin_pwdn     = CAM_PWDN;  cfg.pin_reset    = CAM_RESET;
    cfg.pin_xclk     = CAM_XCLK;
    cfg.pin_sscb_sda = CAM_SIOD;  cfg.pin_sscb_scl = CAM_SIOC;
    cfg.pin_d7 = CAM_Y9; cfg.pin_d6 = CAM_Y8; cfg.pin_d5 = CAM_Y7;
    cfg.pin_d4 = CAM_Y6; cfg.pin_d3 = CAM_Y5; cfg.pin_d2 = CAM_Y4;
    cfg.pin_d1 = CAM_Y3; cfg.pin_d0 = CAM_Y2;
    cfg.pin_vsync = CAM_VSYNC; cfg.pin_href = CAM_HREF; cfg.pin_pclk = CAM_PCLK;
    cfg.xclk_freq_hz = 20000000;
    cfg.ledc_timer   = LEDC_TIMER_1;
    cfg.ledc_channel = LEDC_CHANNEL_1;
    cfg.pixel_format = PIXFORMAT_JPEG;
    cfg.frame_size   = FRAMESIZE_HVGA;
    cfg.jpeg_quality = 10;
    cfg.fb_count     = 2;
    cfg.fb_location  = CAMERA_FB_IN_PSRAM;
    return esp_camera_init(&cfg) == ESP_OK;
}

static void handleCapture() {
    camera_fb_t* fb = esp_camera_fb_get();
    if (!fb) { server.send(503, "text/plain", "Camera error"); return; }
    server.sendHeader("Cache-Control", "no-cache");
    server.sendHeader("Access-Control-Allow-Origin", "*");
    server.send_P(200, "image/jpeg", (const char*)fb->buf, fb->len);
    esp_camera_fb_return(fb);
}

static void handleStream() {
    WiFiClient client = server.client();
    client.println("HTTP/1.1 200 OK");
    client.println("Content-Type: multipart/x-mixed-replace; boundary=frame");
    client.println("Cache-Control: no-cache");
    client.println("Access-Control-Allow-Origin: *");
    client.println();
    while (client.connected()) {
        camera_fb_t* fb = esp_camera_fb_get();
        if (!fb) { delay(10); continue; }
        client.println("--frame");
        client.println("Content-Type: image/jpeg");
        client.printf("Content-Length: %u\r\n\r\n", fb->len);
        client.write(fb->buf, fb->len);
        client.println();
        esp_camera_fb_return(fb);
        delay(80);
    }
}

static void handleRoot() {
    server.send(200, "text/html",
        "<html><body style='margin:0;background:#000'>"
        "<img src='/stream' style='width:100%;height:auto'>"
        "<p style='color:#fff;font-family:monospace;padding:8px'>"
        "<a href='/capture' style='color:#4af'>/capture</a> &nbsp;"
        "<a href='/stream' style='color:#4af'>/stream</a></p></body></html>");
}

static void splash(const char* msg, uint16_t fg = TFT_WHITE) {
    tft.fillScreen(TFT_BLACK);
    tft.setTextColor(fg);
    tft.setTextSize(2);
    tft.setCursor(10, 148);
    tft.print(msg);
}

void setup() {
    Serial.begin(115200);

    ledcSetup(7, 5000, 8);
    ledcAttachPin(LCD_BL, 7);
    ledcWrite(7, 220);

    tft.init();
    tft.setRotation(1);
    splash("Initialising...");

    if (!initCamera()) {
        splash("Camera FAILED", TFT_RED);
        Serial.println("Camera FAILED");
        while (true) delay(1000);
    }
    Serial.println("Camera OK");

    splash("Connecting WiFi...");
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    int t = 0;
    while (WiFi.status() != WL_CONNECTED && t++ < 40) {
        delay(500); Serial.print('.');
    }
    if (WiFi.status() != WL_CONNECTED) {
        splash("WiFi FAILED", TFT_RED);
        while (true) delay(1000);
    }
    Serial.printf("\nIP: %s\n", WiFi.localIP().toString().c_str());

    server.on("/",        handleRoot);
    server.on("/capture", handleCapture);
    server.on("/stream",  handleStream);
    server.begin();

    tft.fillScreen(TFT_BLACK);
    Serial.println("Ready");
}

void loop() {
    server.handleClient();

    camera_fb_t* fb = esp_camera_fb_get();
    if (fb) {
        tft.drawJpg(fb->buf, fb->len, 0, 0, 480, 300);
        esp_camera_fb_return(fb);
    }

    // Status bar
    tft.fillRect(0, 300, 480, 20, 0x0821u);
    tft.setTextColor(TFT_WHITE);
    tft.setTextSize(1);
    tft.setCursor(4, 306);
    tft.print("WATCHING");
    String ip = WiFi.localIP().toString();
    tft.setCursor(480 - ip.length() * 6 - 4, 306);
    tft.setTextColor(0x4BDF);
    tft.print(ip);
}
