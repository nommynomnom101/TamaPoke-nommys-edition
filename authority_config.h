#pragma once

#ifndef TAMAPOKE_PERSONAL_TEST
#define TAMAPOKE_PERSONAL_TEST 0
#endif

#if TAMAPOKE_PERSONAL_TEST
#define TAMAPOKE_SAVE_NAMESPACE "tp_personal1"
#define TAMAPOKE_COLLECTION_ROOT "/tp-personal1"
#else
#define TAMAPOKE_SAVE_NAMESPACE "tamapoke"
#define TAMAPOKE_COLLECTION_ROOT "/collection"
#endif

#ifndef TAMAPOKE_AUTHORITY_BOOT
#define TAMAPOKE_AUTHORITY_BOOT 0
#endif

#ifndef TAMAPOKE_AUTHORITY_GAMEPLAY
#define TAMAPOKE_AUTHORITY_GAMEPLAY 0
#endif

#ifndef TAMAPOKE_ESP32_HYBRID_WRITES
#define TAMAPOKE_ESP32_HYBRID_WRITES 0
#endif

#if TAMAPOKE_PERSONAL_TEST && !TAMAPOKE_AUTHORITY_GAMEPLAY
#error Personal storage isolation requires the complete hybrid game
#endif

#if TAMAPOKE_AUTHORITY_GAMEPLAY && !TAMAPOKE_AUTHORITY_BOOT
#error Full hybrid gameplay requires authority boot
#endif

#if TAMAPOKE_AUTHORITY_GAMEPLAY && (defined(ARDUINO) || defined(ARDUINO_ARCH_ESP32)) && TAMAPOKE_ESP32_HYBRID_WRITES != 1
#error Full ESP32 hybrid gameplay requires the explicit TAMAPOKE_ESP32_HYBRID_WRITES=1 build flag
#endif

#if TAMAPOKE_ESP32_HYBRID_WRITES && (!defined(ARDUINO_ARCH_ESP32) || !TAMAPOKE_AUTHORITY_GAMEPLAY)
#error TAMAPOKE_ESP32_HYBRID_WRITES is only for the full ESP32 hybrid gameplay build
#endif

#if defined(TAMAPOKE_HOST_RECOVERY) && (defined(ARDUINO) || defined(ARDUINO_ARCH_ESP32))
#error TAMAPOKE_HOST_RECOVERY is restricted to isolated host fixtures
#endif

// Compile the complete engine on firmware. Lightweight host tests that stub
// storage only need the core authority API.
#if defined(ARDUINO) || TAMAPOKE_AUTHORITY_GAMEPLAY || defined(TAMAPOKE_HOST_RECOVERY)
#define TAMAPOKE_AUTHORITY_RECOVERY 1
#else
#define TAMAPOKE_AUTHORITY_RECOVERY 0
#endif
