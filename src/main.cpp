#include <camera.h>

#include <opencv2/opencv.hpp>

int main()
{
    YAML::Node config = YAML::LoadFile("camera.yaml");
    
    GXInitLib();
    uint32_t nDev = 0;
    while(true)
    {
        GXUpdateDeviceList(&nDev, 1000);
        if(nDev == 0)
        {
            continue;
        }
        break;
    }

    GX_DEV_HANDLE h = nullptr;
    while (true)
    {
        if(GXOpenDeviceByIndex(1, &h) == GX_STATUS_SUCCESS)
        {
            break;
        }
    }
    


    auto target_format_ = string2PixelFormat(config["format"].as<std::string>("bgr"));
    #ifdef USE_TRT
    auto use_cuda_cvt_ = config["use_cuda_cvt"].as<bool>(false);
    #endif

    init(config, &h);

    cv::Mat img;
    while(true)
    {
        PGX_FRAME_BUFFER pFrame = nullptr;
        if(GXDQBuf(h, &pFrame, 1000) != GX_STATUS_SUCCESS)
        {
            if(cv::waitKey(1) == 27)
            {
            break;
            }
            continue;
        }
        if(pFrame->nStatus == GX_STATUS_SUCCESS)
        {
            if(pFrame->nPixelFormat == GX_PIXEL_FORMAT_BAYER_RG8)
            {
                cv::Mat raw(pFrame->nHeight, pFrame->nWidth, CV_8UC1, pFrame->pImgBuf);
                cv::cvtColor(raw, img, cv::COLOR_BayerRG2BGR);
            }
            if(pFrame->nPixelFormat == GX_PIXEL_FORMAT_MONO8)
            {
                cv::Mat raw(pFrame->nHeight, pFrame->nWidth, CV_8UC1, pFrame->pImgBuf);
                cv::cvtColor(raw, img, cv::COLOR_GRAY2BGR);
            }
            if(pFrame->nPixelFormat == GX_PIXEL_FORMAT_RGB8)
            {
                cv::Mat raw(pFrame->nHeight, pFrame->nWidth, CV_8UC3, pFrame->pImgBuf);
                cv::cvtColor(raw, img, cv::COLOR_RGB2BGR);
            }

            cv::imshow("camera", img);
        }
        GXQBuf(h, pFrame);

        if(cv::waitKey(0) == 27)
        {
            break;
        }
    }

    GXStreamOff(h);
    GXCloseDevice(h);
    GXCloseLib();
    cv::destroyAllWindows();
    return 0;

}
