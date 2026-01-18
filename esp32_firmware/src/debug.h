/**
 * @file debug.h
 * @brief Debug output configuration for ESP32-S2
 *
 * ESP32-S2 requires explicit USB CDC initialization.
 * Include this header in all source files that use Serial for debug.
 */

#pragma once

#include <Arduino.h>
#include <USB.h>
#include <USBCDC.h>

// ESP32-S2 USB Serial - must be declared extern and defined in main.cpp
extern USBCDC USBSerial;

// Map Serial to USBSerial for debug output
#define Serial USBSerial
