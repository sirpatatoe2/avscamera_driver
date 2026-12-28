#pragma once

#ifndef PS3EYE_FRAME_CONVERTER_H
#define PS3EYE_FRAME_CONVERTER_H

#include "FrameBridge.h"

namespace ps3eye_bridge {

inline BYTE ClampByte(LONG value)
{
    return static_cast<BYTE>((value < 0) ? 0 : ((value > 255) ? 255 : value));
}

inline const BYTE* ScaledBgrPixel(
    const std::vector<std::uint8_t>& source,
    UINT32 x,
    UINT32 y,
    UINT32 width,
    UINT32 height)
{
    const UINT32 sx = static_cast<UINT32>(
        (static_cast<ULONGLONG>(x) * kFrameWidth) / width);
    const UINT32 sy = static_cast<UINT32>(
        (static_cast<ULONGLONG>(y) * kFrameHeight) / height);

    return source.data() +
        static_cast<size_t>(sy) * kFrameStride +
        static_cast<size_t>(sx) * kBytesPerPixel;
}

inline void BgrToYuv(const BYTE* bgr, BYTE& y, BYTE& u, BYTE& v)
{
    const LONG b = bgr[0];
    const LONG g = bgr[1];
    const LONG r = bgr[2];

    y = ClampByte(((66 * r + 129 * g + 25 * b + 128) >> 8) + 16);
    u = ClampByte(((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128);
    v = ClampByte(((112 * r - 94 * g - 18 * b + 128) >> 8) + 128);
}

inline HRESULT CopyFrameToSample(
    IMFSample* sample,
    IMFMediaType* mediaType,
    const std::vector<std::uint8_t>& source)
{
    if (!sample || !mediaType || source.size() != kFrameBytes)
        return E_INVALIDARG;

    GUID subtype = GUID_NULL;
    UINT32 width = 0;
    UINT32 height = 0;

    HRESULT hr = mediaType->GetGUID(MF_MT_SUBTYPE, &subtype);
    if (FAILED(hr)) return hr;

    hr = MFGetAttributeSize(mediaType, MF_MT_FRAME_SIZE, &width, &height);
    if (FAILED(hr) || !width || !height) return MF_E_INVALIDMEDIATYPE;

    const bool rgb24 = (subtype == MFVideoFormat_RGB24);
    const bool rgb32 = (subtype == MFVideoFormat_RGB32);
    const bool yuy2 = (subtype == MFVideoFormat_YUY2);
    const bool nv12 = (subtype == MFVideoFormat_NV12);
    if (!rgb24 && !rgb32 && !yuy2 && !nv12)
        return MF_E_INVALIDMEDIATYPE;

    if ((yuy2 || nv12) && ((width & 1) || (height & 1)))
        return MF_E_INVALIDMEDIATYPE;

    const UINT32 bytesPerPixel = rgb24 ? 3u : (rgb32 ? 4u : (yuy2 ? 2u : 1u));
    const ULONGLONG rowBytes64 = static_cast<ULONGLONG>(width) * bytesPerPixel;
    if (rowBytes64 > MAXLONG) return MF_E_INVALIDMEDIATYPE;
    const LONG rowBytes = static_cast<LONG>(rowBytes64);

    ComPtr<IMFMediaBuffer> buffer;
    hr = sample->GetBufferByIndex(0, &buffer);
    if (FAILED(hr) || !buffer) return MF_E_INVALIDMEDIATYPE;

    DWORD maximumLength = 0;
    hr = buffer->GetMaxLength(&maximumLength);
    if (FAILED(hr)) return hr;

    ComPtr<IMF2DBuffer> buffer2D;
    BYTE* firstRow = nullptr;
    BYTE* linearData = nullptr;
    LONG pitch = 0;
    DWORD currentLength = 0;
    bool locked2D = false;
    bool lockedLinear = false;
    DWORD outputLength = 0;

    if (SUCCEEDED(buffer.As(&buffer2D)))
    {
        hr = buffer2D->Lock2D(&firstRow, &pitch);
        locked2D = SUCCEEDED(hr);
    }

    if (!locked2D)
    {
        hr = buffer->Lock(&linearData, &maximumLength, &currentLength);
        if (FAILED(hr)) return hr;
        lockedLinear = true;

        UINT32 rawStride = 0;
        LONG defaultStride = 0;
        if (SUCCEEDED(mediaType->GetUINT32(MF_MT_DEFAULT_STRIDE, &rawStride)))
        {
            defaultStride = static_cast<LONG>(rawStride);
        }
        else if (rgb24)
        {
            defaultStride = static_cast<LONG>((width * 3u + 3u) & ~3u);
        }
        else if (rgb32)
        {
            defaultStride = static_cast<LONG>(width * 4u);
        }
        else if (yuy2)
        {
            defaultStride = static_cast<LONG>(width * 2u);
        }
        else
        {
            defaultStride = static_cast<LONG>(width);
        }

        if (defaultStride == 0)
        {
            hr = MF_E_INVALIDMEDIATYPE;
        }
        else
        {
            const LONG absoluteStride =
                (defaultStride < 0) ? -defaultStride : defaultStride;
            pitch = (defaultStride < 0) ? -absoluteStride : absoluteStride;
            firstRow = linearData;
            if (defaultStride < 0)
                firstRow += static_cast<size_t>(height - 1) * absoluteStride;
        }
    }

    if (SUCCEEDED(hr))
    {
        const LONG absolutePitch = (pitch < 0) ? -pitch : pitch;
        if (!firstRow || absolutePitch < rowBytes ||
            ((yuy2 || nv12) && pitch <= 0))
        {
            hr = MF_E_INVALIDMEDIATYPE;
        }
        else
        {
            ULONGLONG requiredLength64 =
                static_cast<ULONGLONG>(absolutePitch) * height;
            if (nv12) requiredLength64 += requiredLength64 / 2;

            if (requiredLength64 > MAXDWORD ||
                (maximumLength != 0 && requiredLength64 > maximumLength))
            {
                hr = MF_E_BUFFERTOOSMALL;
            }
            else
            {
                outputLength = static_cast<DWORD>(requiredLength64);

                if (rgb24 || rgb32)
                {
                    for (UINT32 y = 0; y < height; ++y)
                    {
                        BYTE* out = firstRow + static_cast<LONG>(y) * pitch;
                        for (UINT32 x = 0; x < width; ++x)
                        {
                            const BYTE* pixel = ScaledBgrPixel(
                                source, x, y, width, height);
                            BYTE* destination = out + x * bytesPerPixel;
                            destination[0] = pixel[0];
                            destination[1] = pixel[1];
                            destination[2] = pixel[2];
                            if (rgb32) destination[3] = 0;
                        }
                    }
                }
                else if (yuy2)
                {
                    for (UINT32 y = 0; y < height; ++y)
                    {
                        BYTE* out = firstRow + static_cast<LONG>(y) * pitch;
                        for (UINT32 x = 0; x < width; x += 2)
                        {
                            const BYTE* p0 = ScaledBgrPixel(source, x, y, width, height);
                            const BYTE* p1 = ScaledBgrPixel(source, x + 1, y, width, height);
                            BYTE y0, u0, v0, y1, u1, v1;
                            BgrToYuv(p0, y0, u0, v0);
                            BgrToYuv(p1, y1, u1, v1);

                            BYTE* pair = out + x * 2;
                            pair[0] = y0;
                            pair[1] = static_cast<BYTE>((static_cast<UINT>(u0) + u1) / 2);
                            pair[2] = y1;
                            pair[3] = static_cast<BYTE>((static_cast<UINT>(v0) + v1) / 2);
                        }
                    }
                }
                else // NV12
                {
                    for (UINT32 y = 0; y < height; ++y)
                    {
                        BYTE* out = firstRow + static_cast<LONG>(y) * pitch;
                        for (UINT32 x = 0; x < width; ++x)
                        {
                            BYTE yy, uu, vv;
                            BgrToYuv(ScaledBgrPixel(source, x, y, width, height),
                                yy, uu, vv);
                            out[x] = yy;
                        }
                    }

                    BYTE* uvPlane = firstRow +
                        static_cast<size_t>(absolutePitch) * height;
                    for (UINT32 y = 0; y < height; y += 2)
                    {
                        BYTE* uvRow = uvPlane +
                            static_cast<size_t>(y / 2) * absolutePitch;
                        for (UINT32 x = 0; x < width; x += 2)
                        {
                            LONG sumU = 0;
                            LONG sumV = 0;
                            for (UINT32 dy = 0; dy < 2; ++dy)
                            {
                                for (UINT32 dx = 0; dx < 2; ++dx)
                                {
                                    BYTE yy, uu, vv;
                                    BgrToYuv(ScaledBgrPixel(source, x + dx, y + dy,
                                        width, height), yy, uu, vv);
                                    sumU += uu;
                                    sumV += vv;
                                }
                            }
                            uvRow[x] = static_cast<BYTE>(sumU / 4);
                            uvRow[x + 1] = static_cast<BYTE>(sumV / 4);
                        }
                    }
                }
            }
        }
    }

    if (locked2D)
        buffer2D->Unlock2D();
    if (lockedLinear)
        buffer->Unlock();

    if (SUCCEEDED(hr) && outputLength != 0)
        hr = buffer->SetCurrentLength(outputLength);

    return hr;
}

} // namespace ps3eye_bridge

#endif // PS3EYE_FRAME_CONVERTER_H
