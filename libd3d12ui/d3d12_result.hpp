#pragma once

#include <Windows.h>
#include <dxgi.h>

namespace corehost::d3d12ui
{
enum class device_result : unsigned char
{
    success,
    device_lost,
    failed,
};

[[nodiscard]] inline device_result classify_result(HRESULT result) noexcept
{
    if (SUCCEEDED(result))
    {
        return device_result::success;
    }
    if (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET ||
        result == DXGI_ERROR_DEVICE_HUNG || result == DXGI_ERROR_DRIVER_INTERNAL_ERROR)
    {
        return device_result::device_lost;
    }
    return device_result::failed;
}
} // namespace corehost::d3d12ui
