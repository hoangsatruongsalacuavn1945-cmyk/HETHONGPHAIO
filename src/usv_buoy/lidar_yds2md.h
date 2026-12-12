#ifndef USV_LIDAR_YDS2MD_H
#define USV_LIDAR_YDS2MD_H

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>

void initYds2mdLidar();
void pollYds2mdLidar();
void setYds2mdPwm(uint8_t pwmVal);
uint8_t getYds2mdPwm();
bool isYds2mdActive();
float getYds2mdScanHz();
void getYds2mdStats(uint16_t &outRpm, uint32_t &outOk, uint32_t &outBad);

// Trả về khoảng cách cm ở 3 vùng (Trước 330..30°, Trái 240..300°, Phải 60..120°)
void getYds2mdSectorCm(bool &hasFront, float &frontCm,
                       bool &hasLeft,  float &leftCm,
                       bool &hasRight, float &rightCm);

// Định dạng JSON /api/lidar vào buffer tĩnh (Zero-Heap, thread-safe)
int formatYds2mdJson(char *outBuf, size_t outSize);

#endif // USV_LIDAR_YDS2MD_H
