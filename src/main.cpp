/* ============================================================
    CoreInk voltage logger — bench tool (v2)
    ============================================================
    Two independent cadences:
      - Serial:   every SERIAL_INTERVAL_MS (default 10 s)
      - Display:  every DISPLAY_INTERVAL_MS (default 60 s)

    Serial output is CSV-friendly:
        millis,volts
        10031,4.312
        20034,4.310
        ...

    The display shows the most recent voltage in big text, plus a
    small log of the last few readings so you can see the trend at
    a glance. No sleep — the device runs continuously so you can
    watch what happens before, during, and after an unplug.

    Note: serial obviously stops working the moment USB is pulled.
    The display is the only readout after that point. The logged
    millis() value lets you correlate display readings with the
    serial trace before unplug.
   ============================================================ */

#include <M5CoreInk.h>
#include <esp_adc_cal.h>
#include "Orbitron_Bold_70.h"
#include "Orbitron_Bold_32.h"
#include "Orbitron_Medium_20.h"

#define BAT_ADC_PIN 35

// Cadences
const uint32_t SERIAL_INTERVAL_MS  = 10000;  // 10 s
const uint32_t DISPLAY_INTERVAL_MS = 60000;  // 60 s

// Match the main firmware's averaging behavior (8 ADC samples).
const uint32_t ADC_AVG_SAMPLES = 8;

// Keep the last N readings in a small ring buffer so the display
// can show recent history.
const int HIST_SIZE = 6;
float    histVolts[HIST_SIZE];
uint32_t histMillis[HIST_SIZE];
int      histCount = 0;
int      histHead  = 0;  // next write slot

Ink_Sprite  canvas(&M5.M5Ink);
LGFX_Sprite gfx;

float getBatteryVoltage() {
    static esp_adc_cal_characteristics_t adc_chars;
    static bool characterized = false;
    if (!characterized) {
        esp_adc_cal_characterize(ADC_UNIT_1, ADC_ATTEN_DB_12, ADC_WIDTH_BIT_12, 3600, &adc_chars);
        characterized = true;
    }
    analogSetPinAttenuation(BAT_ADC_PIN, ADC_11db);
    uint32_t adcValue = 0;
    for (uint32_t i = 0; i < ADC_AVG_SAMPLES; i++) adcValue += analogRead(BAT_ADC_PIN);
    adcValue /= ADC_AVG_SAMPLES;
    return float(esp_adc_cal_raw_to_voltage(adcValue, &adc_chars)) * 25.1f / 5.1f / 1000.0f;
}

void drawGFXString(const char* str, const lgfx::GFXfont* font, int y, bool centred = true, int x = 0, int rightEdge = -1) {
    gfx.setFont(font);
    int32_t tw = gfx.textWidth(str);
    int32_t th = gfx.fontHeight();
    if (centred) x = (200 - tw) / 2;
    else if (rightEdge >= 0) x = rightEdge - tw;
    gfx.setColorDepth(1);
    gfx.createSprite(tw + 2, th + 2);
    gfx.fillSprite(1);
    gfx.setTextColor(0);
    gfx.setCursor(1, 1);
    gfx.print(str);
    for (int32_t py = 0; py < th + 2; py++) {
        for (int32_t px = 0; px < tw + 2; px++) {
            if (gfx.readPixel(px, py) == 0) {
                int cx = x + px; int cy = y + py;
                if (cx >= 0 && cx < 200 && cy >= 0 && cy < 200) canvas.drawPix(cx, cy, 0);
            }
        }
    }
    gfx.deleteSprite();
}

void hRule(int y, int thickness = 1) {
    for (int t = 0; t < thickness; t++) for (int x = 0; x < 200; x++) canvas.drawPix(x, y + t, 0);
}

void renderDisplay() {
    canvas.clear();

    // Title bar
    drawGFXString("V LOGGER", &Orbitron_Medium_20, 1);
    hRule(25, 2);

    if (histCount == 0) {
        drawGFXString("--", &Orbitron_Bold_70, 40);
        canvas.pushSprite();
        return;
    }

    // Most recent reading (big)
    int last = (histHead - 1 + HIST_SIZE) % HIST_SIZE;
    char vBuf[12];
    snprintf(vBuf, sizeof(vBuf), "%.3f", histVolts[last]);
    drawGFXString(vBuf, &Orbitron_Bold_70, 30);
    drawGFXString("V", &Orbitron_Bold_32, 95);

    hRule(120, 1);

    // Recent history list (small font), oldest at top, newest at bottom.
    // Each line shows seconds-since-boot and voltage.
    int lines = (histCount < HIST_SIZE) ? histCount : HIST_SIZE;
    int yLine = 128;
    for (int i = lines - 1; i >= 0; i--) {
        int idx = (histHead - 1 - i + HIST_SIZE) % HIST_SIZE;
        char line[24];
        snprintf(line, sizeof(line), "%lus  %.3fV",
                 (unsigned long)(histMillis[idx] / 1000UL),
                 histVolts[idx]);
        drawGFXString(line, &Orbitron_Medium_20, yLine, false, 4);
        yLine += 12;
        if (yLine > 195) break;
    }

    canvas.pushSprite();
}

void recordSample(float v, uint32_t ms) {
    histVolts[histHead]  = v;
    histMillis[histHead] = ms;
    histHead = (histHead + 1) % HIST_SIZE;
    if (histCount < HIST_SIZE) histCount++;
}

void setup() {
    M5.begin();
    Serial.begin(115200);
    delay(200);

    M5.M5Ink.isInit();
    canvas.creatSprite(0, 0, 200, 200, true);

    Serial.println();
    Serial.println("# CoreInk voltage logger v2");
    Serial.println("# serial: every 10 s, display: every 60 s");
    Serial.println("# format: millis,volts");

    // Initial render so the screen isn't blank before the first
    // 60-second tick.
    float v0 = getBatteryVoltage();
    uint32_t t0 = millis();
    recordSample(v0, t0);
    Serial.print(t0); Serial.print(','); Serial.println(v0, 3);
    renderDisplay();
}

void loop() {
    static uint32_t lastSerial  = 0;
    static uint32_t lastDisplay = 0;

    uint32_t now = millis();

    if (now - lastSerial >= SERIAL_INTERVAL_MS) {
        lastSerial = now;
        float v = getBatteryVoltage();
        recordSample(v, now);
        Serial.print(now); Serial.print(','); Serial.println(v, 3);
    }

    if (now - lastDisplay >= DISPLAY_INTERVAL_MS) {
        lastDisplay = now;
        renderDisplay();
    }

    delay(50);
}