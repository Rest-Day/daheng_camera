#ifndef CAMERA_H
#define CAMERA_H

#include <string>
#include "GxIAPI.h"
#include <yaml-cpp/yaml.h>
#include <iostream>

enum class OutputWay {BGR, RBG, GRAY};

OutputWay string2PixelFormat(const std::string& s);

void set_PixelFormat(const std::string& fmt);
void set_AcquisitionFrameRateEnable(bool enable);
void set_AcquisitionFrameRate(double fps);
void set_ExposureTime(double us);
void set_Gain(double gain);
void set_Gamma(double gamma);
void set_Width(int w);
void set_Height(int h);
void set_OffsetX(int x);
void set_OffsetY(int y);

void init(const YAML::Node& config, const GX_DEV_HANDLE& h);

#endif