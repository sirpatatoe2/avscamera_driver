#pragma once

#ifndef PS3EYE_FRAME_BRIDGE_H
#define PS3EYE_FRAME_BRIDGE_H

#include <Windows.h>
#include <cstdint>
#include <cstring>
#include <vector>

namespace ps3eye_bridge {

constexpr wchar_t kMappingName[] = L"Global\\PS3EyeCaptureFramesV1";
constexpr wchar_t kMutexName[] = L"Global\\PS3EyeCaptureFramesV1_Mutex";
constexpr DWORD kMagic = 0x42334550; // "PE3B"
constexpr DWORD kVersion = 1;
constexpr DWORD kFrameWidth = 640;
constexpr DWORD kFrameHeight = 480;
constexpr DWORD kBytesPerPixel = 3;
constexpr DWORD kFrameStride = kFrameWidth * kBytesPerPixel;
constexpr DWORD kFrameBytes = kFrameStride * kFrameHeight;
constexpr DWORD kSlotCount = 2;
constexpr ULONGLONG kMaxFrameAgeMs = 1000;

struct SharedFrameSlot {
    DWORD active;
    DWORD width;
    DWORD height;
    DWORD stride;
    DWORD byteCount;
    ULONGLONG sequence;
    ULONGLONG timestampMs;
    BYTE pixels[kFrameBytes];
};

struct SharedFrameBuffer {
    DWORD magic;
    DWORD version;
    DWORD totalBytes;
    DWORD slotCount;
    SharedFrameSlot slots[kSlotCount];
};

static_assert(sizeof(SharedFrameBuffer) < MAXDWORD, "Frame bridge mapping is too large");

class Reader {
public:
    Reader() = default;
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;

    ~Reader() { Close(); }

    bool CopyFrame(DWORD slot, std::vector<std::uint8_t>& destination) {
        if (slot >= kSlotCount || !EnsureOpen()) return false;

        const DWORD waitResult = WaitForSingleObject(mutex_, 5);
        if (waitResult != WAIT_OBJECT_0 && waitResult != WAIT_ABANDONED) {
            return false;
        }

        bool copied = false;
        const SharedFrameSlot& source = view_->slots[slot];
        const ULONGLONG now = GetTickCount64();

        if (view_->magic == kMagic &&
            view_->version == kVersion &&
            view_->totalBytes == sizeof(SharedFrameBuffer) &&
            view_->slotCount == kSlotCount &&
            source.active == 1 &&
            source.width == kFrameWidth &&
            source.height == kFrameHeight &&
            source.stride == kFrameStride &&
            source.byteCount == kFrameBytes &&
            source.timestampMs != 0 &&
            now >= source.timestampMs &&
            now - source.timestampMs <= kMaxFrameAgeMs) {
            destination.resize(kFrameBytes);
            std::memcpy(destination.data(), source.pixels, kFrameBytes);
            copied = true;
        }

        ReleaseMutex(mutex_);
        return copied;
    }

    void Close() {
        if (view_) {
            UnmapViewOfFile(view_);
            view_ = nullptr;
        }
        if (mutex_) {
            CloseHandle(mutex_);
            mutex_ = nullptr;
        }
        if (mapping_) {
            CloseHandle(mapping_);
            mapping_ = nullptr;
        }
    }

private:
    bool EnsureOpen() {
        if (view_ && mutex_) return true;

        if (!mapping_) {
            mapping_ = OpenFileMappingW(FILE_MAP_READ, FALSE, kMappingName);
            if (!mapping_) return false;
        }

        if (!mutex_) {
            mutex_ = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, kMutexName);
            if (!mutex_) {
                CloseHandle(mapping_);
                mapping_ = nullptr;
                return false;
            }
        }

        view_ = static_cast<const SharedFrameBuffer*>(
            MapViewOfFile(mapping_, FILE_MAP_READ, 0, 0,
                sizeof(SharedFrameBuffer)));
        if (!view_) {
            Close();
            return false;
        }

        return true;
    }

    HANDLE mapping_ = nullptr;
    HANDLE mutex_ = nullptr;
    const SharedFrameBuffer* view_ = nullptr;
};

} // namespace ps3eye_bridge

#endif // PS3EYE_FRAME_BRIDGE_H
