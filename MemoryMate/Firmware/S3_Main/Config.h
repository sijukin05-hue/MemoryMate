#pragma once
#include "Secrets.h"

#define S3_HOSTNAME "memorymate-s3"
#define HTTP_PORT 80

// Current four-servo assignment requested for the S3.
static const int SERVO_PINS[4] = {15, 16, 17, 18};

// Conservative starting pulse range; calibrate servos/mechanisms individually.
#define SERVO_MIN_US 1000
#define SERVO_MAX_US 2000

#define CAMERA_HEARTBEAT_TIMEOUT_MS 30000

// Tested TFT wiring (1.8-inch 128x160 V1):
// SCK=36, MOSI/SDA=37, DC/A0=38, RESET=39, CS=40.
// Display controller/library and SD-CS are not yet confirmed in firmware.
