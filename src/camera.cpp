#include <camera.h>
enum class OutputWay {BGR, RBG, GRAY};

GX_DEV_HANDLE handle_ = nullptr;



OutputWay string2PixelFormat(const std::string& s)
{
    if(s == "BGR")
    {
        return OutputWay::BGR;
    }
    if(s == "RBG")
    {
        return OutputWay::RBG;
    }
    if(s == "GRAY")
    {
        return OutputWay::GRAY;
    }
}

void set_PixelFormat(const std::string& fmt)
{
    GXSetEnumValueByString(handle_, "PixelFormat", fmt.c_str());
}

void set_AcquisitionFrameRateEnable(bool enable)
{
    GXSetBoolValue(handle_, "AcquisitionFrameRateEnable", enable);
}

void set_AcquisitionFrameRate(double fps)
{
    GXSetFloatValue(handle_, "AcquisitionFrameRate", fps);
}

void set_ExposureTime(double us)
{
    GXSetFloatValue(handle_, "ExposureTime", us);
}

void set_Gain(double gain)
{
    GXSetFloatValue(handle_, "Gain", gain);
}

void set_Gamma(double gamma)
{
    GXSetFloatValue(handle_, "Gamma", gamma);
}

void set_Width(int w)
{
    if (w > 0) GXSetIntValue(handle_, "Width", w);
}

void set_Height(int h)
{
    if (h > 0) GXSetIntValue(handle_, "Height", h);
}

void set_OffsetX(int x)
{
    GXSetIntValue(handle_, "OffsetX", x);
}

void set_OffsetY(int y)
{
    GXSetIntValue(handle_, "OffsetY", y);
}


void init(const YAML::Node& config, const GX_DEV_HANDLE& h)
{
    handle_ = h;
    set_PixelFormat(config["pixel_format"].as<std::string>("BayerRG8"));
    set_AcquisitionFrameRateEnable(config["acquisition_frame_rate_enable"].as<bool>(false));
    set_AcquisitionFrameRate(config["acquisition_frame_rate"].as<double>(30.0));
    set_ExposureTime(config["exposure_time"].as<double>(2000.0));
    set_Gain(config["gain"].as<double>(0.0));
    set_Gamma(config["gamma"].as<double>(1.0));
    set_Width(config["width"].as<int>(0));
    set_Height(config["height"].as<int>(0));
    set_OffsetX(config["offset_x"].as<int>(0));
    set_OffsetY(config["offset_y"].as<int>(0));
}
