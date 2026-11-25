#pragma once
#include <Arduino.h>
#include "power_policy.h"

// RTC PCF85063: hora persistente mientras la placa tenga alimentacion
bool rtcBegin();
uint32_t rtcEpoch();             // segundos unix; 0 si el RTC no es valido
uint32_t rtcReadVerifiedEpoch(); // read-only PCF85063 sample, no driver initialization
void rtcSetEpoch(uint32_t e);

// PMU AXP2101: estado de la bateria
bool batBegin();
void pmuEnablePanel();           // enciende BLDO1 (OLED VDD 3.3V); llamar antes de gfx->begin()
int batPercent();                // 0-100, -1 si no hay bateria conectada
bool batCharging();
bool usbPresent();

// boton PWR del AXP2101: pulsacion larga 4s = apagado fisico (RTC sigue vivo);
// la pulsacion corta la captura el firmware (pantalla on/off)
void pwrSetup();
bool pwrShortPressed();  // sondear en el loop
bool pwrLongPressed(); // one early save request per observed long hold
const PowerSample &powerSample(); // five-second cache; all failed values = -1
void powerBoot();
void powerScreenEvent(bool off);
void powerStatus(bool off, uint8_t brightness);
